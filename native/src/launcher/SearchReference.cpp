#include "launcher/SearchPanel.h"

#include <algorithm>
#include "gfx/FrameClock.h"
#include "ui/Style.h"

#include <cmath>

namespace otb {
bool SearchPanel::ReferenceSearch() const {
    return CompanionSearch() || DexReference();
}

bool SearchPanel::CompanionSearch() const {
    return style::companionBar && !IsRectEmpty(&companionSlot);
}

float SearchPanel::CompanionAnchorWidth() const {
    return CompanionSearch() ? (companionSlot.right - companionSlot.left) / surface.Scale() : 0.f;
}

D2D1_SIZE_F SearchPanel::Preferred() {
    if (CompanionSearch()) return D2D1::SizeF(440.f, shownHeight > 0 ? shownHeight : FitHeight());
    const D2D1_SIZE_F full = ReferenceSearch() ? D2D1::SizeF(536, 448) : D2D1::SizeF(720, 680);
    return shownHeight > 0 ? D2D1::SizeF(full.width, std::min(full.height, shownHeight)) : full;
}

float SearchPanel::FitHeight() {
    if (CompanionSearch()) {
        LayoutCards((width > 0 && width <= 440 ? width : 440.f) - 24.f);
        return std::clamp(52.f + contentHeight + 10.f, 104.f, 420.f);
    }
    const bool reference = ReferenceSearch();
    const float full = reference ? 448.f : 680.f;
    // the suggestions before anything is typed keep the whole panel.
    if (query.empty()) return full;
    const float panelWidth = reference ? 536.f : 720.f;
    LayoutCards(reference ? panelWidth - 24 : std::max(240.f, std::min(1000.f, panelWidth - 84)));
    // header and field around the cards (as in Content).
    const float around = reference ? 12.f + 14.f + 8.f + 38.f : 20.f + 36.f + 12.f + 10.f + 16.f + 44.f;
    return std::clamp(around + contentHeight + 10, reference ? 200.f : 260.f, full);
}

void SearchPanel::ResizeToResults() {
    if (!Visible()) return;
    const float target = FitHeight();
    const float now = shownHeight > 0 ? shownHeight : height;
    if (heightMotion.Moving() && std::abs(heightMotion.to - target) < .5f) return;
    if (std::abs(now - target) < .5f) {
        if (heightMotion.Moving()) {
            FrameClock::Instance().Stop(&heightMotion);
            heightMotion = Tween{};
            shownHeight = target;
            Replace();
        }
        return;
    }
    if (!style::Animations()) {
        FrameClock::Instance().Stop(&heightMotion);
        shownHeight = target;
        Replace();
        return;
    }
    heightMotion.value = now;
    heightMotion.Start(target, .3, 1);
    FrameClock::Instance().Run(&heightMotion, [this](double seconds) {
        if (!Visible()) return false;
        heightMotion.Step(seconds);
        shownHeight = heightMotion.value;
        Replace();
        return heightMotion.Moving();
    });
}

bool SearchPanel::SolidPlate(D2D1_COLOR_F& color) const {
    if (!ReferenceSearch()) {
        return false;
    }
    if (CompanionSearch()) { color = D2D1::ColorF(0x17171C, .96f); return true; }
    color = style::Dark() ? D2D1::ColorF(0x20252D, .9f) : D2D1::ColorF(0xF3F7FA, .83f);
    return true;
}

bool SearchPanel::TunedPlate(ID2D1DeviceContext* c, const D2D1_RECT_F& rect, float corner) const {
    if (!CompanionSearch()) return false;
    Com<ID2D1SolidColorBrush> fill;
    if (FAILED(c->CreateSolidColorBrush(D2D1::ColorF(0x17171C, .96f), fill.Put()))) return false;
    c->FillRoundedRectangle(D2D1::RoundedRect(rect, corner, corner), fill.Get());
    return true;
}

D2D1_POINT_2F SearchPanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F& work) {
    auto at = LauncherPanel::Position(w, h, sw, sh, work);
    if (CompanionSearch()) {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(PlacementMonitor(), &monitor);
        const float s = surface.Scale();
        const float cx = ((companionSlot.left + companionSlot.right) / 2.f - monitor.rcMonitor.left) / s;
        // The palette grows and folds on the same top seam as the compact timer.
        return D2D1::Point2F(std::clamp(cx - w / 2, work.left, std::max(work.left, work.right - w)),
                             std::clamp((companionSlot.top - monitor.rcMonitor.top) / s, 0.f, std::max(0.f, work.bottom - h)));
    }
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
    if (CompanionSearch()) return std::max(0.f, height - 62.f);
    return ReferenceSearch() ? std::max(0.f, height - 72) : std::max(0.f, height - 138);
}
}  // namespace otb
