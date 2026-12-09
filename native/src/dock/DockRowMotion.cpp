#include "dock/Dock.h"
#include "dock/LowerWidgetLane.h"

#include <algorithm>
#include <cmath>
#include "gfx/FrameClock.h"
#include "ui/Style.h"

namespace otb {
void Dock::ReserveLowerWidgets(float dips) {
    if (lowerWidgetDips == dips) return;
    lowerWidgetDips = dips;
    Layout();
    DrawApps();
}

bool Dock::LowerWidgetLane(RECT& lane) const {
    if(style::companionBar){
        RECT box{};if(away||concealedFull||concealedTray||!displayApps||!apps.VisibleFootprint(box))return false;
        const auto gap=LONG(std::lround(8*apps.Scale()));
        lane={box.left+gap,box.top+2,box.left+LONG(std::lround(dexLeft*apps.Scale()))-gap,box.bottom-2};
        return !IsRectEmpty(&lane);
    }
    if (style::dexStyle || style::DockVertical() || away || concealedFull || concealedTray ||
        !displayStatus || !displayApps || !apps.Visible() || !status.Visible()) return false;
    RECT appBox{}, statusBox{};
    MONITORINFO info{sizeof(info)};
    // StatusWindow() tracks the most recently selected dock for popups. Widgets belong
    // to THIS dock: mixing a secondary monitor's status with our apps can cover the tray.
    if (!GetMonitorInfoW(Monitor(), &info) || !GetWindowRect(apps.Handle(), &appBox) ||
        !GetWindowRect(status.Handle(), &statusBox)) return false;
    if (style::companionBar && !appsLeft && !style::DockAtTop()) {
        RECT startBox{};
        if (start.Visible() && GetWindowRect(start.Handle(),&startBox)) {
            const LONG gap=MulDiv(12,GetDpiForWindow(status.Handle()),96);
            // Left of the start/apps cluster: this was the OS-screen lane for folded activities.
            // Exclude the old and new edges while the cluster slides.
            LONG boundary=std::min(startBox.left,appBox.left);
            if (rowMotion.known) boundary=std::min(boundary,std::min(rowMotion.start.left,rowMotion.apps.left));
            if (lowerMoving && !IsRectEmpty(&lowerStartRow)) boundary=std::min(boundary,lowerStartRow.left);
            lane={info.rcMonitor.left+gap,statusBox.top,boundary-gap,statusBox.bottom};
            if (lane.right-lane.left>=MulDiv(82,GetDpiForWindow(status.Handle()),96)) return true;
        }
    }
    return lower_widgets::Resolve(info.rcMonitor, appBox, statusBox, rowMotion.apps, lowerTarget,
        lowerStartRow, lowerMoving, style::DockAtTop(), GetDpiForWindow(status.Handle()), lane);
}

void Dock::MoveRow(const RECT& row, const RECT& button, bool vertical) {
    auto& motion = rowMotion;
    const float scale = apps.Scale();
    const bool samePlane = motion.known && motion.monitor == Monitor() && motion.scale == scale && motion.vertical == vertical &&
        (vertical ? motion.apps.left == row.left && motion.apps.right == row.right : motion.apps.top == row.top && motion.apps.bottom == row.bottom);
    const double along = vertical ? row.top : row.left;
    const double length = vertical ? row.bottom - row.top : row.right - row.left;
    const bool animate = samePlane && style::Animations() && displayApps && apps.Visible() && presence >= 1 &&
                         !concealedFull && !concealedTray && taken == DockPart::None;
    const bool unchanged = samePlane && EqualRect(&row, &motion.apps) && EqualRect(&button, &motion.start);
    motion.apps = row;
    motion.start = button;
    motion.monitor = Monitor();
    motion.scale = scale;
    motion.vertical = vertical;
    motion.known = true;
    motion.along.omega = motion.length.omega = 34;
    motion.along.damping = motion.length.damping = 1;
    motion.along.Target(along);
    motion.length.Target(length);
    if (!animate) {
        SettleRow();
        return;
    }
    if (unchanged) return;
    FrameClock::Instance().Run(&rowKey, [this](double seconds) {
        auto& motion = rowMotion;
        motion.along.Step(std::min(seconds, .05));
        motion.length.Step(std::min(seconds, .05));
        const bool done = motion.along.AtRest() && motion.length.AtRest();
        PlaceRow();
        if (done && lowerMoving) {
            lowerMoving = false;
            if (lowerLaneChanged) lowerLaneChanged();
        }
        DrawStart();
        DrawApps();
        return !done;
    });
}

void Dock::SettleRow() {
    FrameClock::Instance().Stop(&rowKey);
    if (!rowMotion.known) return;
    rowMotion.along.Reset(rowMotion.along.Goal());
    rowMotion.length.Reset(rowMotion.length.Goal());
    PlaceRow();
}

void Dock::PlaceRow() {
    const auto& motion = rowMotion;
    RECT row = motion.apps, button = motion.start;
    const LONG along = LONG(std::lround(motion.along.Value()));
    const LONG length = std::max<LONG>(1, LONG(std::lround(motion.length.Value())));
    if (motion.vertical) {
        const LONG shift = along - row.top;
        row.top = along;
        row.bottom = along + length;
        OffsetRect(&button, 0, shift);
    } else {
        const LONG shift = along - row.left;
        row.left = along;
        row.right = along + length;
        OffsetRect(&button, shift, 0);
    }
    apps.Place(row.left, row.top, row.right - row.left, row.bottom - row.top);
    start.Place(button.left, button.top, button.right - button.left, button.bottom - button.top);
    rowExtent = float(length) / motion.scale;
    const auto shape = AppRect(D2D1::RectF(0, 0, rowExtent, 44));
    apps.SetGlassShape(shape, 22);
    apps.SetInputArea(shape);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(motion.monitor, &info);
    const float baseScale = motion.scale / style::DockZoom();
    const float nextStart = (motion.vertical ? button.top - info.rcMonitor.top : button.left - info.rcMonitor.left) / baseScale;
    const float nextTop = (motion.vertical ? row.left - info.rcMonitor.left : row.top - info.rcMonitor.top) / baseScale;
    const bool changed = startDip != nextStart || topDip != nextTop;
    startDip = nextStart;
    topDip = nextTop;
    startTop = button.top;
    pillTop = row.top;
    if (changed && laidOut) laidOut();
}
}  // namespace otb
