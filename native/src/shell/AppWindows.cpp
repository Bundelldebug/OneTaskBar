#include "shell/AppWindows.h"
#include "shell/WindowActivation.h"
#include "shell/AdminSupport.h"
#include "shell/WindowTable.h"

#include <appmodel.h>
#include <dwmapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <map>
#include <mutex>

#include "core/Background.h"
#include "core/Com.h"
#include "core/Log.h"
#include "search/RecentApps.h"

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
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId() && !appWindow) return false;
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

ProcessFacts ReadProcessFacts(DWORD process) {
    ProcessFacts facts;
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return facts;
    wchar_t path[2048];
    DWORD size = ARRAYSIZE(path);
    if (QueryFullProcessImageNameW(handle, 0, path, &size)) facts.executable.assign(path, size);
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(handle, &created, &exited, &kernel, &user))
        facts.started = (unsigned long long)created.dwHighDateTime << 32 | created.dwLowDateTime;
    // Packaged apps often keep their AppUserModelID on the process rather than on the window.
    // APPLICATION_USER_MODEL_ID_MAX_LENGTH in the Windows SDK; MinGW's appmodel.h leaves it out.
    wchar_t id[130];
    UINT32 length = ARRAYSIZE(id);
    if (GetApplicationUserModelId(handle, &length, id) == ERROR_SUCCESS) facts.appId = id;
    CloseHandle(handle);
    return facts;
}

AppWindow WindowIdentity(HWND window) {
    AppWindow result;
    if (!window || !IsWindow(window) || GetAncestor(window, GA_ROOT) != window) return result;
    const DWORD pid = AppProcessOf(window);
    if (!pid) return result;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return result;
    FILETIME born{}, exit{}, kernel{}, user{};
    wchar_t path[2048]{};
    DWORD length = ARRAYSIZE(path);
    if (GetProcessTimes(process, &born, &exit, &kernel, &user) && QueryFullProcessImageNameW(process, 0, path, &length)) {
        result.started = (static_cast<unsigned long long>(born.dwHighDateTime) << 32) | born.dwLowDateTime;
        result.executable.assign(path, length);
    }
    CloseHandle(process);
    if (result.started && !result.executable.empty() && AppProcessOf(window) == pid) result.handle = window;
    return result;
}
bool SameWindowInstance(HWND window, const std::wstring& executable, unsigned long long started) {
    if (!window || !started || executable.empty()) return false;
    const auto actual = WindowIdentity(window);
    return window == actual.handle && started == actual.started && _wcsicmp(actual.executable.c_str(), executable.c_str()) == 0;
}

std::wstring WindowTitle(HWND window) {
    std::wstring title(MAX_PATH, L'\0');
    for (;;) {
        const int copied = InternalGetWindowText(window, title.data(), int(title.size()));
        if (copied <= 0) return {};
        // A full buffer may have cut the title short.
        if (size_t(copied) + 1 < title.size()) {
            title.resize(copied);
            return title;
        }
        title.resize(title.size() * 2);
    }
}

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
            item.title = WindowTitle(window);
            if (item.title.empty()) return TRUE;
            ProcessFacts facts = window_table::Facts(window, AppProcessOf(window));
            item.appId = AppIdOf(window);
            if (item.appId.empty()) item.appId = std::move(facts.appId);
            item.executable = std::move(facts.executable);
            item.started = facts.started;
            found->windows.push_back(std::move(item));
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&state));
    return state.windows;
}

void ActivateWindow(HWND window) {
    window = activation::Target(window);
    if (!window)
        return;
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
    }
    activation::Request(window);
    admin::Front(window);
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

static void LaunchResolvedApp(const std::wstring& appId, const std::wstring& target, const std::wstring& file,
    const std::function<void(bool)>& completed) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    DWORD error = 0;
    // An entry the shell refused once is started by its program at once from then on.
    static std::mutex gate;
    static std::map<std::wstring, std::pair<std::wstring, std::wstring>> direct;
    std::pair<std::wstring, std::wstring> known;
    {
        std::lock_guard lock(gate);
        if (auto at = direct.find(file); at != direct.end()) known = at->second;
    }
    bool started = !known.first.empty() && Start(known.first, known.second, error);
    if (!known.first.empty() && !started) {
        std::lock_guard lock(gate);
        direct.erase(file);
    }
    if (!started) started = Start(file, L"", error);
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
            {
                std::lock_guard lock(gate);
                direct[file] = {program, arguments};
            }
            Log("launch", "started " + Narrow(program) + " directly");
        } else if (!program.empty()) {
            error = again ? again : error;
        }
    }
    if (completed) completed(started);
    if (started) {
        if (!appId.empty()) {
            recent::Record(appId);
        } else if (const auto dot = target.find_last_of(L'.'); dot != std::wstring::npos && _wcsicmp(target.substr(dot).c_str(), L".exe") == 0) {
            recent::Record(target);
        }
    }
    if (!started && (error == ERROR_ACCESS_DENIED || error == ERROR_PATH_NOT_FOUND || error == ERROR_FILE_NOT_FOUND)) {
        std::wstring text = error == ERROR_ACCESS_DENIED
                                ? L"앱을 열 권한이 없습니다.\n\n이 앱은 다른 사용자 계정의 폴더에 설치되어 있을 수 있습니다. 지금 계정에서 앱을 다시 설치하거나 그 폴더에 접근 권한을 주세요.\n\n" + file
                                : L"앱을 찾을 수 없습니다. 삭제되었거나 옮겨졌을 수 있습니다.\n\n" + file;
        MessageBoxW(nullptr, text.c_str(), L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
    }
    if (SUCCEEDED(com)) CoUninitialize();
}

void LaunchApp(const std::wstring& appId, const std::wstring& target, std::function<void(bool)> completed) {
    std::wstring file = !appId.empty() ? L"shell:AppsFolder\\" + appId : target;
    if (file.empty()) {
        if (completed) completed(false);
        return;
    }
    // started on a thread of its own: the shell takes a few hundred milliseconds to start an app, and on
    // the dock's thread the press, its bounce and the launch picture all waited for it. The foreground right belongs
    // to the process, so the app still comes to the front.
    background::Run("AppWindows.LaunchApp", [file, target, appId, completed = std::move(completed)] {
        LaunchResolvedApp(appId, target, file, completed);
    });
}

}  // namespace otb
