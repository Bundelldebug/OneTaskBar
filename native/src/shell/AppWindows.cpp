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

#include <thread>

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
            LaunchApp(L"", std::wstring(system) + L"\\Taskmgr.exe");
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

namespace {
// what an app's Start entry points at (its shortcut's program and arguments), for starting it directly.
bool LinkTarget(const std::wstring& parsing, std::wstring& program, std::wstring& arguments) {
    Com<IShellItem2> item;
    if (FAILED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, __uuidof(IShellItem2), item.PutVoid())) || !item) return false;
    wchar_t* text = nullptr;
    if (SUCCEEDED(item->GetString(PKEY_Link_TargetParsingPath, &text)) && text) {
        program = text;
        CoTaskMemFree(text);
        text = nullptr;
    }
    if (SUCCEEDED(item->GetString(PKEY_Link_Arguments, &text)) && text) {
        arguments = text;
        CoTaskMemFree(text);
    }
    return !program.empty();
}

bool Start(const std::wstring& file, const std::wstring& arguments, DWORD& error) {
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpFile = file.c_str();
    info.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) return true;
    error = GetLastError();
    return false;
}
}  // namespace

void LaunchApp(const std::wstring& appId, const std::wstring& target) {
    std::wstring file = !appId.empty() ? L"shell:AppsFolder\\" + appId : target;
    if (file.empty()) return;
    // started on a thread of its own: the shell takes a few hundred milliseconds to start an app, and on
    // the dock's thread the press, its bounce and the launch picture all waited for it. The foreground right belongs
    // to the process, so the app still comes to the front.
    std::thread([file, target] {
        HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        DWORD error = 0;
        bool started = Start(file, L"", error);
        // refused (an app kept in another account's folder is out of reach for the shell's own start):
        // the program its entry or shortcut points at is started directly, with this app's rights.
        if (!started) {
            Log("launch", "failed: " + Narrow(file) + " (error " + std::to_string(error) + "), trying its program");
            std::wstring program, arguments;
            for (const std::wstring& entry : {file, target})
                if (!entry.empty() && LinkTarget(entry, program, arguments)) break;
            DWORD again = 0;
            if (!program.empty() && Start(program, arguments, again)) {
                started = true;
                Log("launch", "started " + Narrow(program) + " directly");
            } else if (!program.empty()) {
                error = again ? again : error;
            }
        }
        if (!started && (error == ERROR_ACCESS_DENIED || error == ERROR_PATH_NOT_FOUND || error == ERROR_FILE_NOT_FOUND)) {
            std::wstring text = error == ERROR_ACCESS_DENIED
                                    ? L"앱을 열 권한이 없습니다.\n\n이 앱은 다른 사용자 계정의 폴더에 설치되어 있을 수 있습니다. 지금 계정에서 앱을 다시 설치하거나 그 폴더에 접근 권한을 주세요.\n\n" + file
                                    : L"앱을 찾을 수 없습니다. 삭제되었거나 옮겨졌을 수 있습니다.\n\n" + file;
            MessageBoxW(nullptr, text.c_str(), L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }).detach();
}

}  // namespace otb
