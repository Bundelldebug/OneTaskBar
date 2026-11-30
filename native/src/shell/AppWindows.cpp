#include "shell/AppWindows.h"
#include "shell/AdminSupport.h"

#include <appmodel.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shobjidl.h>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace {

bool Eligible(HWND window, bool allDesktops) {
    if (!IsWindowVisible(window)) return false;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    bool appWindow = (style & WS_EX_APPWINDOW) != 0;
    if ((style & WS_EX_TOOLWINDOW) && !appWindow) return false;
    if (GetWindow(window, GW_OWNER) && !appWindow) return false;
    if (style & WS_EX_NOACTIVATE && !appWindow) return false;
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && (allDesktops ? cloaked & DWM_CLOAKED_APP : cloaked)) return false;
    if (GetWindowTextLengthW(window) == 0) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) return false;
    return true;
}

std::wstring AppIdOf(HWND window) {
    Com<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(window, __uuidof(IPropertyStore), store.PutVoid()))) return {};
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring result;
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal) result = value.pwszVal;
    PropVariantClear(&value);
    return result;
}

std::wstring ExecutableOf(DWORD process) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return {};
    wchar_t path[MAX_PATH * 2];
    DWORD size = ARRAYSIZE(path);
    std::wstring result;
    if (QueryFullProcessImageNameW(handle, 0, path, &size)) result.assign(path, size);
    CloseHandle(handle);
    return result;
}

unsigned long long StartedOf(DWORD process) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    unsigned long long result = 0;
    if (GetProcessTimes(handle, &created, &exited, &kernel, &user))
        result = (unsigned long long)created.dwHighDateTime << 32 | created.dwLowDateTime;
    CloseHandle(handle);
    return result;
}

// Packaged apps often keep their AppUserModelID on the process rather than on the window.
std::wstring ProcessAppId(DWORD process) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return {};
    // APPLICATION_USER_MODEL_ID_MAX_LENGTH in the Windows SDK; MinGW's appmodel.h leaves it out.
    wchar_t id[130];
    UINT32 length = ARRAYSIZE(id);
    std::wstring result;
    if (GetApplicationUserModelId(handle, &length, id) == ERROR_SUCCESS) result = id;
    CloseHandle(handle);
    return result;
}

// A UWP window is an ApplicationFrameHost frame around the app's own CoreWindow; the app is the CoreWindow's process.
DWORD AppProcessOf(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    wchar_t name[64];
    if (GetClassNameW(window, name, ARRAYSIZE(name)) && wcscmp(name, L"ApplicationFrameWindow") == 0) {
        struct Search { DWORD frame, found; } search{process, 0};
        EnumChildWindows(
            window,
            [](HWND child, LPARAM data) -> BOOL {
                auto* s = reinterpret_cast<Search*>(data);
                DWORD owner = 0;
                GetWindowThreadProcessId(child, &owner);
                if (owner != s->frame) {
                    s->found = owner;
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&search));
        if (search.found) process = search.found;
    }
    return process;
}

}  // namespace

std::vector<AppWindow> ListAppWindows(bool allDesktops) {
    struct State {
        std::vector<AppWindow> windows;
        bool all;
    } state{{}, allDesktops};
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            auto* found = reinterpret_cast<State*>(data);
            if (!Eligible(window, found->all)) return TRUE;
            AppWindow item;
            item.handle = window;
            int length = GetWindowTextLengthW(window);
            item.title.resize(length + 1);
            GetWindowTextW(window, item.title.data(), length + 1);
            item.title.resize(length);
            DWORD process = AppProcessOf(window);
            item.appId = AppIdOf(window);
            if (item.appId.empty()) item.appId = ProcessAppId(process);
            item.executable = ExecutableOf(process);
            item.started = StartedOf(process);
            found->windows.push_back(std::move(item));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&state));
    return state.windows;
}

void ActivateWindow(HWND window) {
    // Task Manager runs one instance, and starting it again shows it, minimised or not (C# ElevatedWindows).
    wchar_t kind[32];
    if (GetClassNameW(window, kind, 32) && wcscmp(kind, L"TaskManagerWindow") == 0) {
        wchar_t system[MAX_PATH];
        if (GetSystemDirectoryW(system, MAX_PATH)) {
            LaunchApp(L"", std::wstring(system) + L"\Taskmgr.exe");
            return;
        }
    }
    // An administrator window answers only to the administrator helper, when that support is on.
    if (admin::Activate(window)) return;
    if (IsIconic(window)) {
        if (restoringWindow && restoringWindow(window)) return;
        ShowWindowAsync(window, SW_RESTORE);
    }
    // The click on the dock was this process's input, which normally lets it hand the foreground over.
    if (SetForegroundWindow(window) && GetForegroundWindow() == window) return;
    // Refused (the foreground lock): join the input of the thread in front for the call, as a taskbar does.
    HWND front = GetForegroundWindow();
    DWORD ours = GetCurrentThreadId(), theirs = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    bool attached = theirs && theirs != ours && AttachThreadInput(ours, theirs, TRUE);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    if (attached) AttachThreadInput(ours, theirs, FALSE);
    if (GetForegroundWindow() != window) Log("dock", "foreground refused");
}

void LaunchApp(const std::wstring& appId, const std::wstring& target) {
    std::wstring file = !appId.empty() ? L"shell:AppsFolder\\" + appId : target;
    if (file.empty()) return;
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpFile = file.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) Log("launch", "failed: " + Narrow(file));
}

}  // namespace otb
