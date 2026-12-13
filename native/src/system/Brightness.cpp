#include <vector>
#include <algorithm>
#include "core/Json.h"
#include "system/Brightness.h"

#include <wbemidl.h>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

struct Brightness::Shared {
    HWND target;
    std::mutex gate;
    std::condition_variable wake;
    bool stop = false, refresh = true;
    int wanted = -1;  // a level to apply, -1 for none
    int last = -1;
    std::thread worker;
};

std::wstring LegacyDataFolder();

namespace {

struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value); }
    operator BSTR() const { return value; }
};

int ReadLevel(IWbemServices* services) {
    Com<IEnumWbemClassObject> rows;
    if (FAILED(services->ExecQuery(Bstr(L"WQL"), Bstr(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE"),
                                   WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, rows.Put())))
        return -1;
    Com<IWbemClassObject> row;
    ULONG count = 0;
    if (FAILED(rows->Next(2000, 1, row.Put(), &count)) || count == 0) return -1;
    VARIANT value;
    VariantInit(&value);
    int level = -1;
    if (SUCCEEDED(row->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr))) level = value.vt == VT_UI1 ? value.bVal : value.vt == VT_I4 ? value.lVal : -1;
    VariantClear(&value);
    return level;
}

void WriteLevel(IWbemServices* services, int level) {
    Com<IEnumWbemClassObject> rows;
    if (FAILED(services->ExecQuery(Bstr(L"WQL"), Bstr(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE"),
                                   WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, rows.Put())))
        return;
    Com<IWbemClassObject> row;
    ULONG count = 0;
    if (FAILED(rows->Next(2000, 1, row.Put(), &count)) || count == 0) return;
    VARIANT path;
    VariantInit(&path);
    if (FAILED(row->Get(L"__PATH", 0, &path, nullptr, nullptr)) || path.vt != VT_BSTR) return;
    Com<IWbemClassObject> type, signature, input;
    BSTR className = SysAllocString(L"WmiMonitorBrightnessMethods"), method = SysAllocString(L"WmiSetBrightness");
    if (SUCCEEDED(services->GetObject(className, 0, nullptr, type.Put(), nullptr)) &&
        SUCCEEDED(type->GetMethod(method, 0, signature.Put(), nullptr)) && SUCCEEDED(signature->SpawnInstance(0, input.Put()))) {
        VARIANT timeout, value;
        VariantInit(&timeout);
        VariantInit(&value);
        timeout.vt = VT_I4;
        timeout.lVal = 0;
        value.vt = VT_UI1;
        value.bVal = BYTE(level);
        input->Put(L"Timeout", 0, &timeout, 0);
        input->Put(L"Brightness", 0, &value, 0);
        services->ExecMethod(path.bstrVal, method, 0, nullptr, input.Get(), nullptr, nullptr);
    }
    SysFreeString(className);
    SysFreeString(method);
    VariantClear(&path);
}

// external monitors through DDC/CI — the backlight their own menu changes. Mode
// MonitorBrightnessMode: 0 automatic (only when there is no built-in panel), 1 always, 2 never. dxva2 is loaded on use.
struct PhysicalMonitor {
    HANDLE handle;
    wchar_t description[128];
};
struct Ddc {
    using Count = BOOL(WINAPI*)(HMONITOR, DWORD*);
    using Get = BOOL(WINAPI*)(HMONITOR, DWORD, PhysicalMonitor*);
    using Destroy = BOOL(WINAPI*)(DWORD, PhysicalMonitor*);
    using Read = BOOL(WINAPI*)(HANDLE, DWORD*, DWORD*, DWORD*);
    using Write = BOOL(WINAPI*)(HANDLE, DWORD);
    Count count = nullptr;
    Get get = nullptr;
    Destroy destroy = nullptr;
    Read read = nullptr;
    Write write = nullptr;
    Ddc() {
        HMODULE module = LoadLibraryExW(L"dxva2.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return;
        count = reinterpret_cast<Count>(GetProcAddress(module, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
        get = reinterpret_cast<Get>(GetProcAddress(module, "GetPhysicalMonitorsFromHMONITOR"));
        destroy = reinterpret_cast<Destroy>(GetProcAddress(module, "DestroyPhysicalMonitors"));
        read = reinterpret_cast<Read>(GetProcAddress(module, "GetMonitorBrightness"));
        write = reinterpret_cast<Write>(GetProcAddress(module, "SetMonitorBrightness"));
    }
    bool Ready() const { return count && get && destroy && read && write; }
};

bool MonitorsWanted(bool builtIn) {
    int mode = std::clamp(int(Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MonitorBrightnessMode"].Number(0)), 0, 2);
    return mode == 1 || (mode == 0 && !builtIn);
}

// Applies `level` (0..100) to every DDC/CI monitor, or (level < 0) reads the first one; -1 when none answers.
int Monitors(int level) {
    static Ddc ddc;
    if (!ddc.Ready()) return -1;
    std::vector<HMONITOR> screens;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) {
        reinterpret_cast<std::vector<HMONITOR>*>(data)->push_back(monitor);
        return TRUE;
    }, LPARAM(&screens));
    int found = -1;
    for (HMONITOR screen : screens) {
        DWORD count = 0;
        if (!ddc.count(screen, &count) || !count || count > 8) continue;
        std::vector<PhysicalMonitor> physical(count);
        if (!ddc.get(screen, count, physical.data())) continue;
        for (auto& item : physical) {
            DWORD low = 0, current = 0, high = 0;
            if (!ddc.read(item.handle, &low, &current, &high) || high <= low) continue;
            if (level >= 0) {
                if (ddc.write(item.handle, DWORD(low + (high - low) * level / 100.0 + .5))) found = level;
            } else if (found < 0) {
                found = int((current - low) * 100.0 / (high - low) + .5);
            }
        }
        ddc.destroy(count, physical.data());
    }
    return found;
}

static void ApplyWantedBrightness(auto& shared, HRESULT& init, auto& locator, auto& services) {
    while (true) {
        int wanted;
        bool refresh;
        {
            std::unique_lock<std::mutex> lock(shared->gate);
            shared->wake.wait(lock, [&] { return shared->stop || shared->refresh || shared->wanted >= 0; });
            if (shared->stop) break;
            wanted = shared->wanted;
            refresh = shared->refresh;
            shared->wanted = -1;
            shared->refresh = false;
        }
        bool builtIn = services && ReadLevel(services.Get()) >= 0;
        bool monitors = MonitorsWanted(builtIn);
        if (wanted >= 0 && monitors) Monitors(wanted);
        if (!services && !monitors) {
            PostMessageW(shared->target, Brightness::kBrightnessMessage, WPARAM(-1), 0);
            continue;
        }
        if (wanted >= 0 && builtIn) WriteLevel(services.Get(), wanted);
        if (refresh || wanted >= 0) {
            int level = builtIn ? ReadLevel(services.Get()) : -1;
            if (level < 0 && monitors) level = wanted >= 0 ? wanted : Monitors(-1);
            {
                std::lock_guard<std::mutex> lock(shared->gate);
                shared->last = level;
            }
            PostMessageW(shared->target, Brightness::kBrightnessMessage, WPARAM(level), 0);
        }
    }
    services = {};
    locator = {};
    if (SUCCEEDED(init)) CoUninitialize();
}

void Work(std::shared_ptr<Brightness::Shared> shared) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Com<IWbemLocator> locator;
    Com<IWbemServices> services;
    BSTR space = SysAllocString(L"ROOT\\WMI");
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, locator.PutVoid())) &&
        SUCCEEDED(locator->ConnectServer(space, nullptr, nullptr, nullptr, 0, nullptr, nullptr, services.Put())))
        CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                          EOAC_NONE);
    SysFreeString(space);
    ApplyWantedBrightness(shared, init, locator, services);
}

}  // namespace

Brightness::Brightness(HWND target) : shared(std::make_shared<Shared>()) {
    shared->target = target;
    shared->worker = std::thread(Work, shared);
}

Brightness::~Brightness() {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->stop = true;
    }
    shared->wake.notify_all();
    if (shared->worker.joinable()) shared->worker.join();
}

void Brightness::Refresh() {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->refresh = true;
    }
    shared->wake.notify_all();
}

void Brightness::Set(int level) {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->wanted = std::max(0, std::min(100, level));
        shared->last = shared->wanted;
    }
    shared->wake.notify_all();
}

int Brightness::Last() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->last;
}

}  // namespace otb
