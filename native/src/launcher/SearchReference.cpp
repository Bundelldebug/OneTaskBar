#include "launcher/SearchPanel.h"

#include <algorithm>
#include "ui/Style.h"

namespace otb {
bool SearchPanel::ReferenceSearch() const {
    return Reference95() && style::dexStyle;
}

D2D1_SIZE_F SearchPanel::Preferred() {
    return ReferenceSearch() ? D2D1::SizeF(536, 448) : D2D1::SizeF(720, 680);
}

bool SearchPanel::SolidPlate(D2D1_COLOR_F& color) const {
    if (!ReferenceSearch()) {
        return false;
    }
    color = style::Dark() ? D2D1::ColorF(0x20252D, .9f) : D2D1::ColorF(0xF3F7FA, .83f);
    return true;
}

D2D1_POINT_2F SearchPanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F& work) {
    auto at = LauncherPanel::Position(w, h, sw, sh, work);
    if (!ReferenceSearch() || !sourceBounds) {
        return at;
    }
    const RECT source = sourceBounds();
    if (IsRectEmpty(&source)) {
        return at;
    }
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(PlacementMonitor(), &monitor);
    RECT intersection{};
    if (!IntersectRect(&intersection, &source, &monitor.rcMonitor)) {
        return at;
    }
    const float center = ((source.left + source.right) / 2.f - monitor.rcMonitor.left) / surface.Scale();
    at.x = std::clamp(center - w / 2, work.left, std::max(work.left, work.right - w));
    return at;
}

float SearchPanel::ViewHeight() const {
    return ReferenceSearch() ? std::max(0.f, height - 72) : std::max(0.f, height - 138);
}
}  // namespace otb
