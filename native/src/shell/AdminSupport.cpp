#include "shell/AdminSupport.h"

#include <shellapi.h>
#include <shlobj.h>

#include <atomic>

#include "core/Log.h"
#include "shell/AppControl.h"
#include "shell/LogonTask.h"
#include "shell/OutsideRun.h"

namespace otb::admin {

namespace {

constexpr wchar_t kTask[] = L"OneTaskBar.Native.Admin";
constexpr wchar_t kHelperClass[] = L"OneTaskBar.Native.AdminHelper";
constexpr UINT kActivate = WM_APP + 1, kMinimize = WM_APP + 2, kQuit = WM_APP + 3;

std::atomic<int> registered{-1};
ULONGLONG started = 0;

std::wstring HelperFolder() {
    PWSTR folder = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder))) result = std::wstring(folder) + L"\\OneTaskBar Helper";
    CoTaskMemFree(folder);
    return result;
}

bool SelfElevated() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD length = 0;
    bool result = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) &&
                  GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &length) && elevation.TokenIsElevated;
    if (token) CloseHandle(token);
    return result;
}

HWND Helper() { return FindWindowW(kHelperClass, nullptr); }

bool Ask(UINT message, HWND window) {
    HWND helper = Helper();
    if (!helper) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(helper, &process);
    AllowSetForegroundWindow(process);
    DWORD_PTR answer = 0;
    return SendMessageTimeoutW(helper, message, reinterpret_cast<WPARAM>(window), 0, SMTO_ABORTIFHUNG, 240, &answer) && answer == 1;
}

// ---- the helper process ----

HHOOK hook = nullptr;
bool switching = false;
HWND cachedWindow = nullptr;
bool cachedElevated = false;
ULONGLONG cachedAt = 0, appSeen = 0;

bool ForegroundElevated() {
    HWND front = GetForegroundWindow();
    if (!front) return false;
    if (front != cachedWindow || GetTickCount64() - cachedAt > 2000) {
        cachedWindow = front;
        cachedElevated = Elevated(front);
        cachedAt = GetTickCount64();
    }
    return cachedElevated;
}

// Only Alt+Tab is handed to the app, and only while an administrator window has the keyboard; every other key goes to
// that window untouched. While the app's switcher is up every key is sent, so Escape, the arrows and Alt reach it.
LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
        bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        bool alt = (data->flags & LLKHF_ALTDOWN) || GetAsyncKeyState(VK_MENU) < 0;
        bool win = GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0;
        bool winShortcut = data->vkCode == VK_LWIN || data->vkCode == VK_RWIN ||
                           (win && (data->vkCode == 'S' || data->vkCode == 'Q' || data->vkCode == VK_TAB));
        bool owned = switching || (down && data->vkCode == VK_TAB && alt) || winShortcut;
        if (owned && !(data->flags & LLKHF_INJECTED) && ForegroundElevated()) {
            LPARAM bits = (down ? kDown : 0) | (alt ? kAlt : 0) | (GetAsyncKeyState(VK_SHIFT) < 0 ? kShift : 0) |
                          (GetAsyncKeyState(VK_CONTROL) < 0 ? kControl : 0) | (win ? kWin : 0);
            DWORD_PTR answer = 0;
            HWND app = FindWindowW(AppControl::kClass, nullptr);
            if (app && SendMessageTimeoutW(app, kRemoteKey, data->vkCode, bits, SMTO_ABORTIFHUNG, 80, &answer)) {
                switching = (answer & 2) != 0;
                if (answer & 4) {
                    INPUT inputs[3]{};
                    inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = 0xE8; inputs[0].ki.dwExtraInfo = 0x4F54424B;
                    inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = 0xE8; inputs[1].ki.dwFlags = KEYEVENTF_KEYUP; inputs[1].ki.dwExtraInfo = 0x4F54424B;
                    inputs[2].type = INPUT_KEYBOARD; inputs[2].ki.wVk = WORD(data->vkCode); inputs[2].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY; inputs[2].ki.dwExtraInfo = 0x4F54424B;
                    SendInput(3, inputs, sizeof(INPUT));
                } else if (answer & 8) {
                    INPUT inputs[2]{};
                    inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = 0xE8; inputs[0].ki.dwExtraInfo = 0x4F54424B;
                    inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = 0xE8; inputs[1].ki.dwFlags = KEYEVENTF_KEYUP; inputs[1].ki.dwExtraInfo = 0x4F54424B;
                    SendInput(2, inputs, sizeof(INPUT));
                }
                if (answer & 1) return 1;
            } else {
                switching = false;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

LRESULT CALLBACK HelperProcedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    HWND target = reinterpret_cast<HWND>(w);
    switch (message) {
    case kActivate:
        if (!IsWindow(target)) return 0;
        if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
        return SetForegroundWindow(target) ? 1 : 0;
    case kMinimize:
        if (!IsWindow(target)) return 0;
        ShowWindow(target, SW_MINIMIZE);
        return 1;
    case kQuit:
    case WM_CLOSE:
        PostQuitMessage(0);
        return 1;
    case WM_TIMER:
        // With the app gone for a while there is nothing to help, and the file must be free for an update.
        if (FindWindowW(AppControl::kClass, nullptr)) appSeen = GetTickCount64();
        else if (GetTickCount64() - appSeen > 20000) PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, w, l);
    }
}

// ---- turning it on and off (elevated) ----

bool Register(bool on) {
    std::wstring folder = HelperFolder();
    if (folder.empty()) return false;
    std::wstring helper = folder + L"\\OneTaskBarHelper.exe";
    if (HWND running = Helper()) {
        DWORD process = 0;
        GetWindowThreadProcessId(running, &process);
        HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process);
        PostMessageW(running, kQuit, 0, 0);
        if (handle) {
            WaitForSingleObject(handle, 3000);
            CloseHandle(handle);
        }
    }
    if (on) {
        wchar_t self[MAX_PATH];
        CreateDirectoryW(folder.c_str(), nullptr);
        if (!GetModuleFileNameW(nullptr, self, MAX_PATH) || !CopyFileW(self, helper.c_str(), FALSE)) return false;
        return logon::RegisterElevated(kTask, helper, L"--admin-helper");
    }
    bool removed = !logon::Exists(kTask) || logon::Remove(kTask);
    DeleteFileW(helper.c_str());
    RemoveDirectoryW(folder.c_str());
    return removed;
}

}  // namespace

bool Registered() {
    int value = registered.load();
    if (value < 0) {
        value = logon::Exists(kTask) ? 1 : 0;
        registered = value;
    }
    return value == 1;
}

std::wstring Set(bool on) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    outside::Result result = outside::Run(on ? L"--admin-elevate on" : L"--admin-elevate off", 190);
    // What counts is what Windows now reports.
    registered = -1;
    bool now = Registered();
    std::wstring message;
    if (now == on) {
        message = on ? L"관리자 권한 창 지원을 켰습니다" : L"관리자 권한 창 지원을 껐습니다";
        started = 0;
        if (on) EnsureRunning();
    } else if (result == outside::Result::kCancelled) {
        message = L"Windows 확인을 취소해 변경하지 않았습니다";
    } else if (result == outside::Result::kTimedOut) {
        message = L"Windows 확인이 끝나지 않아 변경하지 않았습니다";
    } else {
        message = L"관리자 권한 설정을 저장하지 못했습니다";
    }
    CoUninitialize();
    return message;
}

void EnsureRunning() {
    if (!Registered() || Helper()) return;
    ULONGLONG now = GetTickCount64();
    if (started && now - started < 30000) return;
    started = now;
    if (!logon::Start(kTask)) Log("admin", "helper did not start");
}

void Quit() {
    if (HWND helper = Helper()) PostMessageW(helper, kQuit, 0, 0);
}

bool Elevated(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process) return false;
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    // A process this user cannot even open is treated as elevated: that is what Windows answers for one.
    if (!handle) return GetLastError() == ERROR_ACCESS_DENIED;
    HANDLE token = nullptr;
    bool result = false;
    if (!OpenProcessToken(handle, TOKEN_QUERY, &token)) {
        result = GetLastError() == ERROR_ACCESS_DENIED;
    } else {
        TOKEN_ELEVATION elevation{};
        DWORD length = 0;
        result = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &length) && elevation.TokenIsElevated;
        CloseHandle(token);
    }
    CloseHandle(handle);
    return result;
}

bool Activate(HWND window) {
    if (!Registered() || !Elevated(window)) return false;
    if (Ask(kActivate, window)) return true;
    EnsureRunning();
    return false;
}

bool Minimize(HWND window) { return Registered() && Elevated(window) && Ask(kMinimize, window); }

void Close(HWND window) {
    if (PostMessageW(window, WM_CLOSE, 0, 0) || GetLastError() != ERROR_ACCESS_DENIED) return;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process) return;
    wchar_t system[MAX_PATH];
    if (!GetSystemDirectoryW(system, MAX_PATH)) return;
    std::wstring file = std::wstring(system) + L"\\taskkill.exe", parameters = L"/PID " + std::to_wstring(process);
    ShellExecuteW(nullptr, L"runas", file.c_str(), parameters.c_str(), nullptr, SW_HIDE);
}

int RunHelper() {
    if (!SelfElevated()) return 2;
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\OneTaskBar.Native.AdminHelper");
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    WNDCLASSW type{};
    type.lpfnWndProc = &HelperProcedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kHelperClass;
    RegisterClassW(&type);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kHelperClass, L"One TaskBar · Administrator helper", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    if (!window) return 1;
    // The app runs without administrator rights; these three messages may come up to this window.
    for (UINT message : {kActivate, kMinimize, kQuit}) ChangeWindowMessageFilterEx(window, message, MSGFLT_ALLOW, nullptr);
    appSeen = GetTickCount64();
    SetTimer(window, 1, 3000, nullptr);
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, &Hook, type.hInstance, 0);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    if (hook) UnhookWindowsHookEx(hook);
    DestroyWindow(window);
    CloseHandle(single);
    return 0;
}

void RunElevate(const std::wstring& commandLine) {
    bool on = outside::Word(commandLine, L"--admin-elevate") == L"on";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t self[MAX_PATH];
    outside::Result result = outside::Result::kFailed;
    std::wstring sid = logon::CurrentSid();
    if (GetModuleFileNameW(nullptr, self, MAX_PATH) && !sid.empty()) {
        std::wstring parameters = std::wstring(L"--admin-register ") + (on ? L"on " : L"off ") + sid;
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = L"runas";
        info.lpFile = self;
        info.lpParameters = parameters.c_str();
        info.nShow = SW_HIDE;
        if (ShellExecuteExW(&info) && info.hProcess) {
            DWORD code = 1;
            if (WaitForSingleObject(info.hProcess, 180000) == WAIT_OBJECT_0) GetExitCodeProcess(info.hProcess, &code);
            CloseHandle(info.hProcess);
            if (code == 0) result = outside::Result::kDone;
        } else if (GetLastError() == ERROR_CANCELLED) {
            result = outside::Result::kCancelled;
        }
    }
    outside::Finish(commandLine, result);
}

int RunRegister(const std::wstring& commandLine) {
    size_t at = commandLine.find(L"--admin-register ");
    if (at == std::wstring::npos || !SelfElevated()) return 2;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool on = outside::Word(commandLine, L"--admin-register") == L"on";
    size_t sid = commandLine.find(L' ', at + 17);
    // A standard user entering another account's password would register the task for that account instead.
    if (sid == std::wstring::npos || commandLine.compare(sid + 1, logon::CurrentSid().size(), logon::CurrentSid()) != 0) return 3;
    bool done = Register(on);
    Log("admin", std::string(on ? "register " : "remove ") + (done ? "done" : "failed"));
    return done ? 0 : 1;
}

}  // namespace otb::admin
