#include "launcher/LauncherPanel.h"

#include <algorithm>

#include "ui/Style.h"

namespace otb {

bool LauncherPanel::DexReference() const {
    return Reference95() && style::dexStyle;
}

bool LauncherPanel::Reference95() const {
    return style::Version() == 95;
}

void LauncherPanel::BeginReference(bool reopening) {
    const bool selected = Reference95() && !activitySource && !replacing && IsRectEmpty(&morphFrom) && !budded;
    if (!selected) {
        if (reference)
            surface.SetContentClip(nullptr);
        reference = false;
        return;
    }
    reference = true;
    if (!reopening) {
        referencePhase = Tween{};
        referencePhase.value = style::Animations() ? 0.f : 1.f;
    }
    referencePhase.Start(1, .42, .88);
    rising = false;
    rise = -1;
    appear = 1;
    DrawReferencePose();
}

void LauncherPanel::DrawReferencePose() {
    float phase = std::clamp(referencePhase.value, 0.f, 1.f);
    bool launcher = style == Style::Launcher;
    // The reference launcher grows out of a narrow silhouette at the taskbar. Status sheets keep their top edge.
    float horizontal = launcher ? .62f + .38f * phase : .88f + .12f * phase;
    float vertical = launcher ? .28f + .72f * phase : .74f + .26f * phase;
    float anchorX = topSide == 1 ? 0.f : topSide == 2 ? 1.f : .5f;
    float anchorY = topSide ? 0.f : 1.f;
    float left = width * anchorX * (1 - horizontal);
    float top = height * anchorY * (1 - vertical);
    referenceShape = D2D1::RectF(left, top, left + width * horizontal, top + height * vertical);
    DrawGlass(referenceShape);
    surface.SetPlateOpacity(std::min(1.f, phase * 3.5f));
    surface.SetBackdropOpacity(std::min(1.f, phase * 3.5f));
    float content = std::clamp((phase - .08f) / .76f, 0.f, 1.f);
    float scale = std::min(horizontal, vertical);
    float shift = 0;
    Motion(content, scale, anchorX, anchorY, shift);
    if (phase >= 1) {
        surface.SetContentClip(nullptr);
        return;
    }
    // A moving content visual has its own coordinates. Map the plate back into them before applying its clip.
    float dx = width * anchorX * (1 - scale);
    float dy = height * anchorY * (1 - scale) + shift;
    auto clipBox = D2D1::RectF((referenceShape.left - dx) / scale, (referenceShape.top - dy) / scale,
                              (referenceShape.right - dx) / scale, (referenceShape.bottom - dy) / scale);
    Com<ID2D1RoundedRectangleGeometry> outline;
    float corner = radius / scale;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(clipBox, corner, corner), outline.Put());
    surface.SetContentClip(outline.Get());
}

bool LauncherPanel::StepReference(double seconds) {
    bool moving = referencePhase.Moving();
    if (!moving && seconds > 0)
        return false;
    referencePhase.Step(seconds);
    DrawReferencePose();
    if (moving)
        Render();
    return referencePhase.Moving();
}

}  // namespace otb
