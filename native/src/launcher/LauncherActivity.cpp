#include "launcher/LauncherPanel.h"

#include <algorithm>
#include "ui/Style.h"

namespace otb {
HMONITOR LauncherPanel::PlacementMonitor() const {
    if (activitySource) return MonitorFromRect(&activityBud.source, MONITOR_DEFAULTTONEAREST);
    return topSide ? style::DockMonitor() : style::PanelMonitor();
}
void LauncherPanel::OpenAtActivity(const Bud& source) {
    HideNow();
    activitySource = !IsRectEmpty(&source.source);
    activityBud = source;
    topNext = 0;
    if (activityBud.take) activityBud.take(0);
    Open();
    if ((!style::Glass95() || !style::Animations()) && activityBud.take) activityBud.take(1);
}
void LauncherPanel::ReleaseActivity() {
    if (!activitySource) return;
    activitySource = false;
    const auto release = activityBud.release;
    activityBud = Bud{};
    if (release) release();
}
D2D1_POINT_2F LauncherPanel::ActivityPosition(const MONITORINFO& info) {
    const float scale = surface.Scale();
    const float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / scale;
    const float screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    const auto& source = activityBud.source;
    const float minimumWidth = activityBud.keepSourceWidth ? (source.right - source.left) / scale : 0.f;
    width = std::min(std::max(width, minimumWidth), std::max(1.f, screenWidth - 16));
    height = std::min(height, std::max(1.f, screenHeight - 16));
    const float centerX = ((source.left + source.right) / 2.f - info.rcMonitor.left) / scale;
    const float centerY = ((source.top + source.bottom) / 2.f - info.rcMonitor.top) / scale;
    const float left = std::clamp(centerX - width / 2, 8.f, std::max(8.f, screenWidth - width - 8));
    const bool below = activityBud.attachment == Bud::Attachment::Top ||
                       (activityBud.attachment == Bud::Attachment::Automatic && centerY < screenHeight / 2);
    const float top = below ? (source.top - info.rcMonitor.top) / scale : (source.bottom - info.rcMonitor.top) / scale - height;
    return D2D1::Point2F(left, std::clamp(top, 8.f, std::max(8.f, screenHeight - height - 8)));
}
}  // namespace otb
