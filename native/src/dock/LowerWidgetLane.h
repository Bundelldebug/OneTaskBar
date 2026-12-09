#pragma once
#include <windows.h>
#include <algorithm>

namespace otb::lower_widgets {
// All inputs are physical pixels in the primary dock's own monitor coordinate system.
// A moving row must yield the union of its two ends. A widening status capsule wins
// immediately; a shrinking one gives its space back only after the HWND has moved.
inline bool Resolve(RECT screen, RECT apps, RECT status, RECT targetApps, RECT targetStatus,
                    RECT startApps, bool moving, bool topEdge, int dpi, RECT& lane) {
    lane = {};
    if (dpi <= 0 || IsRectEmpty(&screen) || IsRectEmpty(&status) || IsRectEmpty(&apps)) return false;
    const LONG gap = std::max<LONG>(1, MulDiv(12, dpi, 96));
    const auto sharesBand = [&](const RECT& box) {
        return box.top < status.bottom && box.bottom > status.top &&
               box.left < screen.right && box.right > screen.left;
    };
    LONG end = std::clamp(status.left, screen.left, screen.right);
    if (sharesBand(targetStatus)) end = std::min(end, targetStatus.left);
    LONG begin = screen.left;
    if (sharesBand(apps)) begin = std::max(begin, apps.right);
    if (sharesBand(targetApps)) begin = std::max(begin, targetApps.right);
    if (moving && sharesBand(startApps)) begin = std::max(begin, startApps.right);
    lane = {begin + gap, status.top, end - gap, status.bottom};
    // At extreme scales/very wide tray reservations the remaining space cannot hold
    // even one widget and its paging control. Keep every pin operable on a second line.
    if (lane.right - lane.left < MulDiv(82, dpi, 96)) {
        lane.left = screen.left + gap;
        const LONG shift = (topEdge ? 1 : -1) * ((status.bottom - status.top) + gap);
        OffsetRect(&lane, 0, shift);
        if (lane.right - lane.left < MulDiv(82, dpi, 96)) lane.right = screen.right - gap;
    }
    return lane.right > lane.left && lane.top >= screen.top && lane.bottom <= screen.bottom;
}
} // namespace otb::lower_widgets
