#include "shell/WindowActivation.h"
#include "core/Log.h"
#include "core/ThreadLocal.h"
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace otb::activation {
namespace detail {
thread_local unsigned attached = 0;
std::wstring Class(HWND window) {
    wchar_t name[128]{};
    GetClassNameW(window, name, 128);
    return name;
}
bool Within(HWND root, HWND child) {
    return child && (child == root || IsChild(root, child));
}
bool Owned(HWND window, HWND owner) {
    for (int i = 0; window && i < 16; ++i) {
        window = GetWindow(window, GW_OWNER);
        if (window == owner)
            return true;
    }
    return false;
}
bool Hosted(HWND child, HWND root) {
    return Class(child) == L"Windows.UI.Core.CoreWindow" && Class(root) == L"ApplicationFrameWindow";
}
bool Responsive(HWND window, UINT message = WM_NULL, UINT timeout = 60) {
    DWORD_PTR answer = 0;
    SetLastError(ERROR_SUCCESS);
    return window && (SendMessageTimeoutW(ResponseTarget(window), message, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, timeout, &answer) ||
                      GetLastError() == ERROR_ACCESS_DENIED);
}
bool Stamp(DWORD& value) {
    LASTINPUTINFO info{sizeof(info)};
    if (!GetLastInputInfo(&info))
        return false;
    value = info.dwTime;
    return true;
}
class Links {
public:
    ~Links() {
        for (auto at = threads.rbegin(); at != threads.rend(); ++at) {
            AttachThreadInput(GetCurrentThreadId(), *at, FALSE);
            --attached;
        }
    }
    bool Join(DWORD thread) {
        if (!thread || thread == GetCurrentThreadId() || std::find(threads.begin(), threads.end(), thread) != threads.end())
            return true;
        if (!AttachThreadInput(GetCurrentThreadId(), thread, TRUE))
            return false;
        threads.push_back(thread);
        ++attached;
        return true;
    }
private:
    std::vector<DWORD> threads;
};
DWORD InputThread(HWND foreground) {
    GUITHREADINFO info{sizeof(info)};
    if (foreground == GetForegroundWindow() && GetGUIThreadInfo(0, &info) &&
        (Root(info.hwndActive) == Root(foreground) || Within(Root(foreground), info.hwndFocus))) {
        DWORD input = GetWindowThreadProcessId(info.hwndFocus, nullptr);
        if (input)
            return input;
    }
    return GetWindowThreadProcessId(ResponseTarget(foreground), nullptr);
}
void Focus(HWND window, Links& links) {
    if (!ForegroundIs(window))
        return;
    GUITHREADINFO info{sizeof(info)};
    if (GetGUIThreadInfo(0, &info) && info.hwndFocus != window && Within(window, info.hwndFocus) && IsWindowEnabled(info.hwndFocus))
        return;  // retain a real edit control that already owns focus
    HWND content = Content(window);
    if (!IsWindow(content) || !Responsive(content, WM_NULL, 40))
        return;
    if (links.Join(GetWindowThreadProcessId(content, nullptr)) && ForegroundIs(window))
        SetFocus(content);
}
void Raise(HWND window) {
    // HWND_TOP preserves the existing topmost group. Only minimized windows are restored elsewhere.
    SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    BringWindowToTop(window);
    SetForegroundWindow(window);
}
void HostedForeground(HWND window) {
    HWND child = Content(window);
    if (child != window && Hosted(child, window))
        SetForegroundWindow(child);
}
bool Confirm(HWND window, Links& links) {
    if (!ForegroundIs(window))
        return false;
    // Already active is not proof of being above another ordinary window.
    SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    BringWindowToTop(window);
    if (!ForegroundIs(window))
        return false;
    Focus(window, links);
    return true;
}

class Retry {
public:
    Retry() {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"OneTaskBar.ActivationRetry";
        type.lpfnWndProc = Procedure;
        RegisterClassW(&type);
        window = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                 nullptr, type.hInstance, this);
    }
    ~Retry() {
        Clear();
        if (window)
            DestroyWindow(window);
    }
    void Arm(HWND chosen, HWND original, DWORD stamp, bool minimized) {
        Clear();
        target = chosen;
        source = original;
        input = stamp;
        restore = minimized;
        thread = GetWindowThreadProcessId(target, &process);
        if (!window || !SetTimer(window, 1, 60, nullptr))
            Clear();
    }
    void Clear() {
        if (window)
            KillTimer(window, 1);
        target = source = nullptr;
    }
    bool Active() const { return target != nullptr; }
private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Retry*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Retry*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self && message == WM_TIMER && w == 1) {
            self->Run();
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }
    void Run() {
        HWND chosen = target, original = source;
        Clear();
        DWORD latest = 0, pid = 0;
        HWND foreground = GetForegroundWindow();
        if (!IsWindow(chosen) || GetWindowThreadProcessId(chosen, &pid) != thread || pid != process ||
            !Stamp(latest) || latest != input || (!restore && IsIconic(chosen)))
            return;
        if (Root(foreground) != Root(original) && !ForegroundIs(Target(chosen)))
            return;  // a later window choice owns the foreground now
        if (!Try(chosen, restore))
            Log("activation", "foreground not confirmed after explicit switch");
    }
    HWND window = nullptr, target = nullptr, source = nullptr;
    DWORD input = 0, process = 0, thread = 0;
    bool restore = false;
};
ThreadLocal<std::unique_ptr<Retry>> retry;
}

HWND Root(HWND window) {
    if (!window || !IsWindow(window))
        return nullptr;
    HWND root = GetAncestor(window, GA_ROOT);
    return root ? root : window;
}
HWND Target(HWND window) {
    window = Root(window);
    if (!window || IsWindowEnabled(window))
        return window;
    auto eligible = [window](HWND candidate) {
        return candidate && IsWindowVisible(candidate) && IsWindowEnabled(candidate) &&
               !(GetWindowLongPtrW(candidate, GWL_EXSTYLE) & WS_EX_NOACTIVATE) && detail::Owned(candidate, window);
    };
    HWND popup = GetLastActivePopup(window);
    if (eligible(popup))
        return popup;
    struct Search { HWND owner, found; } search{window, nullptr};
    EnumWindows([](HWND candidate, LPARAM value) -> BOOL {
        auto& state = *reinterpret_cast<Search*>(value);
        if (IsWindowVisible(candidate) && IsWindowEnabled(candidate) &&
            !(GetWindowLongPtrW(candidate, GWL_EXSTYLE) & WS_EX_NOACTIVATE) && detail::Owned(candidate, state.owner)) {
            state.found = candidate;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found ? search.found : window;
}
HWND ResponseTarget(HWND window) {
    HWND root = Root(window);
    return root && root != window && detail::Hosted(window, root) ? root : window;
}
HWND Content(HWND window) {
    if (!IsWindow(window))
        return nullptr;
    GUITHREADINFO info{sizeof(info)};
    DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (GetGUIThreadInfo(thread, &info) && info.hwndFocus != window && detail::Within(window, info.hwndFocus) && IsWindowEnabled(info.hwndFocus))
        return info.hwndFocus;
    HWND content = nullptr;
    EnumChildWindows(window, [](HWND child, LPARAM value) -> BOOL {
        if (IsWindowVisible(child) && IsWindowEnabled(child) && detail::Class(child) == L"Windows.UI.Core.CoreWindow") {
            *reinterpret_cast<HWND*>(value) = child;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&content));
    return content ? content : window;
}
bool ForegroundIs(HWND window) {
    HWND foreground = GetForegroundWindow();
    return window && foreground && Root(foreground) == Root(window);
}
void CancelMenu(HWND window) {
    if (IsWindow(window) && detail::Responsive(window))
        detail::Responsive(window, WM_CANCELMODE, 40);
}
bool Try(HWND window, bool restore) {
    window = Target(window);
    HWND original = GetForegroundWindow();
    if (!window || !detail::Responsive(window))
        return false;
    if (original && !ForegroundIs(window) && !detail::Responsive(original))
        return false;
    if (GetForegroundWindow() != original && !ForegroundIs(window))
        return false;
    if (IsIconic(window)) {
        if (!restore)
            return false;
        ShowWindowAsync(window, SW_RESTORE);
    }
    detail::Links links;
    detail::Raise(window);
    if (!ForegroundIs(window))
        detail::HostedForeground(window);
    if (detail::Confirm(window, links))
        return true;
    HWND foreground = GetForegroundWindow();
    if (foreground && foreground != original && !ForegroundIs(window))
        return false;
    if (foreground && !detail::Responsive(foreground, WM_CANCELMODE, 40))
        return false;
    if (GetForegroundWindow() != foreground)
        return false;
    // Keep every successful link even if a hosted/AppContainer destination denies one optional attachment.
    links.Join(GetWindowThreadProcessId(ResponseTarget(foreground), nullptr));
    links.Join(detail::InputThread(foreground));
    links.Join(GetWindowThreadProcessId(window, nullptr));
    detail::Raise(window);
    if (!ForegroundIs(window))
        detail::HostedForeground(window);
    return detail::Confirm(window, links);
}
void Request(HWND window) {
    window = Target(window);
    if (!window)
        return;
    HWND original = GetForegroundWindow();
    DWORD input = 0;
    bool knownInput = detail::Stamp(input), minimized = IsIconic(window) != FALSE;
    auto& retry = detail::retry.Get();
    if (retry)
        retry->Clear();
    bool confirmed = Try(window);
    if (knownInput) {
        if (!retry)
            retry = std::make_unique<detail::Retry>();
        retry->Arm(window, original, input, minimized);
    } else if (!confirmed) {
        Log("activation", "foreground not confirmed after explicit switch");
    }
}
void Shutdown() { detail::retry.Reset(); }
bool Pending() {
    auto* retry = detail::retry.Peek();
    return retry && *retry && (*retry)->Active();
}
unsigned AttachedQueues() { return detail::attached; }
}
