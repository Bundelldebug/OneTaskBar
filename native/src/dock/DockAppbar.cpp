#include "dock/Dock.h"
#include "custom/MaximizedArea.h"

namespace otb {

bool Dock::NeedsReservation(int pixels, const RECT& bounds) const {
    return bandDirty || pixels != reservedBand || (pixels > 0 && (!appbar || !EqualRect(&reservedBounds, &bounds)));
}

void Dock::QueueDisplayReflow() {
    if (displayReflowPosted) return;
    displayReflowPosted = PostMessageW(apps.Handle(), kDisplayReflowMessage, 0, 0) != FALSE;
}

void Dock::ReserveAppBarEdge(int& heightPixels, auto& data, auto& send, MONITORINFO& info) {
    // Handles can survive a topology change. Retire the old registration when its rectangle changed too.
    if (appbar && !EqualRect(&reservedBounds, &info.rcMonitor)) {
        send(ABM_REMOVE);
        custom::maxarea::Released(data.hWnd);
        appbar = false;
    }
    if (!appbar) {
        appbar = send(ABM_NEW) != 0;
        if (!appbar) return;
    }
    data.uEdge = reservedSide;
    data.rc = info.rcMonitor;
    auto hold = [&] {
        if (reservedSide == ABE_TOP) data.rc.bottom = data.rc.top + heightPixels;
        else if (reservedSide == ABE_LEFT) data.rc.right = data.rc.left + heightPixels;
        else if (reservedSide == ABE_RIGHT) data.rc.left = data.rc.right - heightPixels;
        else data.rc.top = data.rc.bottom - heightPixels;
    };
    // Shell callbacks can arrive during negotiation; commit bookkeeping before calling it and reject reentry.
    reservedBand = heightPixels;
    reservedBounds = info.rcMonitor;
    bandDirty = false;
    hold();
    send(ABM_QUERYPOS);
    hold();
    if (send(ABM_SETPOS) && !appbarProbe) custom::maxarea::Approved(data.hWnd,MonitorFromRect(&info.rcMonitor,MONITOR_DEFAULTTONULL),data.uEdge,data.rc);
    else custom::maxarea::Released(data.hWnd);
}

void Dock::Reserve(int heightPixels) {
    if (reservingBand) return;
    reservingBand = true;
    struct Reset { bool& busy; ~Reset() { busy = false; } } reset{reservingBand};
    if (!displayApps) heightPixels = 0;
    APPBARDATA data{sizeof(data)};
    data.hWnd = apps.Handle();
    data.uCallbackMessage = kAppbarMessage;
    auto send = [&](DWORD message) {
        return appbarProbe ? appbarProbe(message, &data) : SHAppBarMessage(message, &data);
    };
    if (heightPixels <= 0) {
        if (appbar) send(ABM_REMOVE);
        custom::maxarea::Released(data.hWnd);
        appbar = false;
        reservedBand = 0;
        reservedBounds = {};
        bandDirty = false;
        return;
    }
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(reservedMonitor ? reservedMonitor : Monitor(), &info) && !GetMonitorInfoW(Monitor(), &info)) return;
    return ReserveAppBarEdge(heightPixels, data, send, info);
}

}  // namespace otb
