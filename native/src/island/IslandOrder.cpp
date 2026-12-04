#include "launcher/ActivityOrigin.h"
#include "island/Island.h"
#include "core/ThreadLocal.h"
#include <algorithm>

namespace otb {
namespace {
ThreadLocal<std::vector<Island*>> watchers;
}

void Island::WatchOrder(bool watch) {
    auto& watching = watchers.Get();
    watch = watch && !(outputOrigin && outputOrigin->Active());
    if (!watch) {
        if (orderHook) {
            UnhookWinEvent(orderHook);
        }
        orderHook = nullptr;
        orderPosted = false;
        watching.erase(std::remove(watching.begin(), watching.end(), this), watching.end());
        return;
    }
    if (!orderHook) {
        orderHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (orderHook) {
            watching.push_back(this);
        }
    }
}

void Island::QueueOrder(bool showing) {
    if (!orderPosted && Expanded() && (showing || IsWindowVisible(Handle()))) {
        orderPosted = PostMessageW(Handle(), kOrderMessage, 0, 0) != FALSE;
    }
}

void CALLBACK Island::ForegroundEvent(HWINEVENTHOOK hook, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!window || object != OBJID_WINDOW || child || window != GetForegroundWindow()) {
        return;
    }
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) {
        return;
    }
    for (Island* island : watchers.Get()) {
        if (island->orderHook != hook || !island->Expanded() || !IsWindowVisible(island->Handle())) {
            continue;
        }
        HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (monitor != MonitorFromWindow(island->Handle(), MONITOR_DEFAULTTONEAREST)) {
            continue;
        }
        RECT bounds{};
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(monitor, &screen);
        if (GetWindowRect(window, &bounds) && bounds.left <= screen.rcMonitor.left && bounds.top <= screen.rcMonitor.top &&
            bounds.right >= screen.rcMonitor.right && bounds.bottom >= screen.rcMonitor.bottom) {
            continue;
        }
        island->QueueOrder();
    }
}

void Island::KeepAbove() {
    if (outputOrigin && outputOrigin->Active()) return;
    if (!Expanded() || !IsWindowVisible(Handle())) {
        return;
    }
    SetWindowPos(Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
}  // namespace otb
