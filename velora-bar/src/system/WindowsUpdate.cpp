#include "system/WindowsUpdate.h"

#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "core/Log.h"

namespace otb::winupdate_com {
// Named namespace (never anonymous) per native/README.md for GCC devirtualization safety.
struct ISystemInformation : IDispatch {
    virtual HRESULT STDMETHODCALLTYPE get_OemHardwareSupportLink(BSTR* retval) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RebootRequired(VARIANT_BOOL* retval) = 0;
};
}  // namespace otb::winupdate_com

namespace otb::winupdate {

namespace {

constexpr CLSID kClsidSystemInformation = {0xC01B9BA0, 0xBEA7, 0x41BA, {0xB6, 0x04, 0xD0, 0xA3, 0x6F, 0x46, 0x91, 0x33}};
constexpr IID kIidSystemInformation = {0xADE87BF7, 0x7B56, 0x4275, {0x8F, 0xAB, 0xB9, 0xB0, 0xE5, 0x91, 0x84, 0x4B}};
constexpr DWORD kShutdownInstallUpdates = 0x00000040;
constexpr DWORD kShutdownPoweroff = 0x00000008;
constexpr DWORD kShutdownRestart = 0x00000004;
constexpr DWORD kShutdownHybrid = 0x00000200;

std::mutex gate;
std::condition_variable wake;
std::thread worker;
bool running = false;
bool checkNow = false;
HWND targetWindow = nullptr;
UINT targetMessage = 0;
std::atomic<bool> pending{false};
std::atomic<int> probeOverride{-1};  // -1 none, 0 false, 1 true

struct WorkerGuard {
    ~WorkerGuard() { Stop(); }
} workerGuard;

bool RegKeyExists(const wchar_t* subkey) {
    HKEY key = nullptr;
    LONG result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey, 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (result == ERROR_SUCCESS && key) {
        RegCloseKey(key);
        return true;
    }
    return false;
}

bool QueryWuaRebootRequired() {
    bool reboot = false;
    winupdate_com::ISystemInformation* info = nullptr;
    HRESULT hr = CoCreateInstance(kClsidSystemInformation, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
                                  kIidSystemInformation, reinterpret_cast<void**>(&info));
    if (SUCCEEDED(hr) && info) {
        VARIANT_BOOL flag = VARIANT_FALSE;
        if (SUCCEEDED(info->get_RebootRequired(&flag)) && flag != VARIANT_FALSE) {
            reboot = true;
        }
        info->Release();
    }
    return reboot;
}

bool QueryPendingReboot() {
    if (RegKeyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired")) {
        return true;
    }
    if (RegKeyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending")) {
        return true;
    }
    if (RegKeyExists(L"SOFTWARE\\Microsoft\\WindowsUpdate\\Orchestrator\\RebootRequired")) {
        return true;
    }
    return QueryWuaRebootRequired();
}

void EnableShutdownPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return;
    }
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid)) {
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
    }
    CloseHandle(token);
}

bool RunUpdatePowerAction(bool restart) {
    EnableShutdownPrivilege();
    const DWORD reason = SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_UPGRADE | SHTDN_REASON_FLAG_PLANNED;
    using InitiateShutdownFn = DWORD(WINAPI*)(LPWSTR, LPWSTR, DWORD, DWORD, DWORD);
    if (HMODULE advapi = GetModuleHandleW(L"advapi32.dll")) {
        auto fn = reinterpret_cast<InitiateShutdownFn>(reinterpret_cast<void*>(GetProcAddress(advapi, "InitiateShutdownW")));
        if (fn) {
            DWORD flags = kShutdownInstallUpdates | (restart ? kShutdownRestart : (kShutdownPoweroff | kShutdownHybrid));
            DWORD err = fn(nullptr, nullptr, 0, flags, reason);
            if (err == ERROR_SUCCESS) {
                return true;
            }
            if (!restart) {
                err = fn(nullptr, nullptr, 0, kShutdownInstallUpdates | kShutdownPoweroff, reason);
                if (err == ERROR_SUCCESS) {
                    return true;
                }
            }
            Log("winupdate", std::string("InitiateShutdownW failed: ") + std::to_string(err));
        }
    }
    return ExitWindowsEx(restart ? EWX_REBOOT : (EWX_SHUTDOWN | EWX_POWEROFF), reason) != FALSE;
}

void WorkerLoop() {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        bool state = QueryPendingReboot();
        bool previous = pending.exchange(state);
        if (state != previous) {
            HWND notify = nullptr;
            UINT msg = 0;
            {
                std::lock_guard<std::mutex> lock(gate);
                notify = targetWindow;
                msg = targetMessage;
            }
            if (notify && msg) {
                PostMessageW(notify, msg, state ? 1 : 0, 0);
            }
        }
        std::unique_lock<std::mutex> lock(gate);
        wake.wait_for(lock, std::chrono::seconds(60), [] { return !running || checkNow; });
        if (!running) {
            break;
        }
        checkNow = false;
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
}

}  // namespace

void Start(HWND notifyWindow, UINT notifyMessage) {
    std::lock_guard<std::mutex> lock(gate);
    targetWindow = notifyWindow;
    targetMessage = notifyMessage;
    if (running) {
        checkNow = true;
        wake.notify_all();
        return;
    }
    running = true;
    checkNow = false;
    worker = std::thread(WorkerLoop);
}

void Stop() {
    {
        std::lock_guard<std::mutex> lock(gate);
        running = false;
        targetWindow = nullptr;
        targetMessage = 0;
    }
    wake.notify_all();
    if (worker.joinable()) {
        worker.join();
    }
}

void RefreshNow() {
    {
        std::lock_guard<std::mutex> lock(gate);
        checkNow = true;
    }
    wake.notify_all();
}

bool RestartPending() {
    int forced = probeOverride.load();
    if (forced >= 0) {
        return forced != 0;
    }
    return pending.load();
}

void OpenSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:windowsupdate", nullptr, nullptr, SW_SHOWNORMAL);
}

bool ShutdownWithUpdate() { return RunUpdatePowerAction(false); }

bool RestartWithUpdate() { return RunUpdatePowerAction(true); }

void SetProbePending(std::optional<bool> state) {
    probeOverride.store(state ? (*state ? 1 : 0) : -1);
}

}  // namespace otb::winupdate
