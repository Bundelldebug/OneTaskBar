#pragma once
#include <windows.h>
#include <algorithm>

namespace otb {
// DockGeometry.Beside, in screen pixels. Applies to previews, overflow and the tray on all four edges.
inline RECT DockBeside(const RECT& anchor, int width, int height, const RECT& work, int edge, int gap) {
    int x = (anchor.left + anchor.right - width) / 2, y = anchor.top - height - gap;
    if (edge == 1)
        y = anchor.bottom + gap;
    else if (edge == 0 || edge == 2) {
        x = edge == 0 ? anchor.right + gap : anchor.left - width - gap;
        y = (anchor.top + anchor.bottom - height) / 2;
    }
    x = std::clamp<int>(x, work.left + 8, std::max<int>(work.left + 8, work.right - width - 8));
    y = std::clamp<int>(y, work.top + 8, std::max<int>(work.top + 8, work.bottom - height - 8));
    return RECT{x, y, x + width, y + height};
}
}  // namespace otb
