#include "settings/SettingsWindow.h"
#include "gfx/Colours.h"
#include "settings/SettingsLayout.h"
#include "ui/FluidLook.h"
#include "ui/Motion.h"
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
    const float w = windowWidth, h = windowHeight, corner = CornerRadius();
    surface.SetBackdropHidden(!fluid);
    surface.DrawPlate([fluid, w, h, corner](ID2D1DeviceContext* context) {
        if (!fluid)
            return;
        auto all = D2D1::RectF(0, 0, w, h);
        Fill(context, all, corner, style::Day() ? Rgb(colour::kSettingsFluid, .78f) : Rgb(colour::kSettingsFluidDark, .88f));
        fluid_look::Field(context, all, all, corner, fluid_look::FieldAlpha(2));
        fluid_look::Rim(context, D2D1::RectF(.7f, .7f, w - .7f, h - .7f), corner, 1.2f, .16f, .85f);
    });
}

void SettingsWindow::ShowMotion() {
    float opacity = 1, scale = 1, liftY = 0;
    if (style::Animations()) {
        if (closing >= 0) {
            float t = Ease(closing / .18);
            opacity = closeFrom * (1 - t);
            scale = 1.f - .03f * t;
            liftY = 10.f * t;
        } else {
            double p = std::clamp(opening / .24, 0.0, 1.0);
            opacity = Ease(opening / .18);
            float spring = float(SpringPosition(p, .84));
            scale = .955f + .045f * spring;
            liftY = 14.f * (1.f - spring);
        }
    }
    bool animating = style::Animations() && (closing >= 0 || opening < .26);
    if (!animating && opacity == shownOpacity)
        return;
    shownOpacity = opacity;
    surface.SetContentMotion(opacity, animating ? scale : 1.f, .5f, .5f, animating ? liftY : 0.f);
    surface.SetPlateOpacity(opacity);
    surface.SetBackdropOpacity(opacity);
}

void SettingsWindow::Dismiss() {
    if (!surface.Visible())
        return;
    if (!style::Animations()) {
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
