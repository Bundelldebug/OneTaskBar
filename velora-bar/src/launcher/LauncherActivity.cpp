#include "launcher/LauncherPanel.h"

#include <algorithm>
#include "ui/Style.h"

namespace otb {
HMONITOR LauncherPanel::PlacementMonitor() const {
    if (activitySource) return MonitorFromRect(&activityBud.source, MONITOR_DEFAULTTONEAREST);
    if(statusActive)return MonitorFromRect(&statusButton,MONITOR_DEFAULTTONEAREST);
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

void LauncherPanel::PoseActivityContent() {
    // Keep the whole inset card inside the current outline. Revealing its final-size bitmap by a height clip
    // cuts its dark bottom square until the last frame; scale it uniformly and map the clip back to that space.
    const auto shape = unfold->Shape();
    const float left = std::clamp(shape.left, 0.f, width);
    const float right = std::clamp(shape.right, left, width);
    const float top = std::clamp(shape.top, 0.f, height);
    const float bottom = std::clamp(shape.bottom, top, height);
    const float scale = std::clamp(std::min((right - left) / std::max(1.f, width), (bottom - top) / std::max(1.f, height)), .001f, 1.f);
    const bool above = activityBud.attachment == Bud::Attachment::Bottom;
    const float x = (left + right - width * scale) / 2;
    const float y = above ? bottom - height * scale : top;
    activityContentPose = D2D1::RectF(x, y, x + width * scale, y + height * scale);
    const float originX = scale < .99999f ? x / (width * (1 - scale)) : .5f;
    const float originY = scale < .99999f ? y / (height * (1 - scale)) : .5f;
    if (auto cut = unfold->Cut()) {
        Com<ID2D1TransformedGeometry> mapped;
        Graphics::Instance().D2DFactory()->CreateTransformedGeometry(cut.Get(),
            D2D1::Matrix3x2F::Translation(-x, -y) * D2D1::Matrix3x2F::Scale(1 / scale, 1 / scale), mapped.Put());
        if (mapped) surface.SetContentClip(mapped.Get());
    }
    const float alpha = std::clamp(float((bloom - .14) / .16), 0.f, 1.f);
    const float eased = alpha * alpha * (3 - 2 * alpha);
    Motion(eased, scale, originX, originY, 0);
}
}  // namespace otb
