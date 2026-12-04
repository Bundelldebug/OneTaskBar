#include "launcher/ActivityOrigin.h"
#include "launcher/NowBar.h"
#include "core/ThreadLocal.h"
#include <algorithm>
#include <vector>

namespace otb {
namespace {
ThreadLocal<std::vector<NowBar*>> watchers;
}

void NowBar::WatchOrder(bool watch) {
    auto& watched = watchers.Get();
    watch = watch && !(outputOrigin && outputOrigin->Active());
    if (!watch) {
        if (orderHook)
            UnhookWinEvent(orderHook);
        orderHook = nullptr;
        orderPosted = false;
        watched.erase(std::remove(watched.begin(), watched.end(), this), watched.end());
        return;
    }
    if (orderHook)
        return;
    orderHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundEvent,
                                0, 0, WINEVENT_OUTOFCONTEXT);
    if (orderHook)
        watched.push_back(this);
}

void CALLBACK NowBar::ForegroundEvent(HWINEVENTHOOK hook, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!window || object != OBJID_WINDOW || child || window != GetForegroundWindow())
        return;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId())
        return;  // let our settings, menus and other panels take their requested order
    for (NowBar* bar : watchers.Get()) {
        if (bar->orderHook != hook || bar->orderPosted || !bar->shown || !bar->expanded || bar->concealed)
            continue;
        if (MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != MonitorFromWindow(bar->Handle(), MONITOR_DEFAULTTONEAREST))
            continue;
        RECT bounds{};
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &screen);
        if (GetWindowRect(window, &bounds) && bounds.left <= screen.rcMonitor.left && bounds.top <= screen.rcMonitor.top &&
            bounds.right >= screen.rcMonitor.right && bounds.bottom >= screen.rcMonitor.bottom)
            continue;  // the fullscreen owner decides when to conceal the bar
        bar->orderPosted = PostMessageW(bar->Handle(), kOrderMessage, 0, 0) != FALSE;
    }
}

void NowBar::KeepAbove() {
    if (outputOrigin && outputOrigin->Active()) return;
    if (!shown || !expanded || concealed || !IsWindowVisible(Handle()))
        return;
    // Opening changes the picture inside a fixed host. Reassert its existing topmost policy even if Place is a no-op.
    SetWindowPos(Handle(), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
}
