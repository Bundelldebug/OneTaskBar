#include "settings/SettingsWindow.h"
#include "settings/SettingsLayout.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"

#include <algorithm>

namespace otb {
using namespace settings;
using namespace settings::layout;
namespace {
float Ease(double progress) {
    float value = float(std::clamp(progress, 0.0, 1.0));
    return value * value * (3 - 2 * value);
}
}

void SettingsWindow::PreparePlate() {
    if (!plateDirty)
        return;
    plateDirty = false;
    bool fluid = style::Fluid();
    surface.SetBackdropHidden(!fluid);
    surface.DrawPlate([fluid](ID2D1DeviceContext* context) {
        if (!fluid)
            return;
        auto all = D2D1::RectF(0, 0, kWidth, kHeight);
        Fill(context, all, 28, style::Day() ? Rgb(0xF3F1F0, .78f) : Rgb(0x181B27, .88f));
        fluid_look::Field(context, all, all, 28, fluid_look::FieldAlpha(2));
        fluid_look::Rim(context, D2D1::RectF(.7f, .7f, kWidth - .7f, kHeight - .7f), 28, 1.2f, .16f, .85f);
    });
}

void SettingsWindow::ShowMotion() {
    float opacity = 1;
    if (style::Fluid() && style::Animations())
        opacity = closing >= 0 ? closeFrom * (1 - Ease(closing / .18)) : Ease(opening / .2);
    if (opacity == shownOpacity)
        return;
    shownOpacity = opacity;
    surface.SetContentMotion(opacity, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(opacity);
    surface.SetBackdropOpacity(opacity);
}

void SettingsWindow::Dismiss() {
    if (!surface.Visible())
        return;
    if (!style::Fluid() || !style::Animations()) {
        Hide();
        return;
    }
    if (closing >= 0)
        return;
    Focus(nullptr);
    view.combo = nullptr;
    view.slider = nullptr;
    dragging = {};
    down = {nullptr, 0};
    if (GetCapture() == surface.Handle())
        ReleaseCapture();
    closeFrom = std::max(0.f, shownOpacity);
    closing = 0;
    Animate();
}
}  // namespace otb
