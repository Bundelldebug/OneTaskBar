#include "launcher/QuickPanel.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "ui/Style.h"

namespace otb {

float QuickPanel::ReferenceHeight() const {
    int rows = 0;
    for (const auto& slot : Presented())
        rows = std::max(rows, slot.y + slot.rows);
    float natural = (editing ? 94.f : 98.f) + std::max(0.f, rows * 70.f - 10) + (editing ? 65.f : 54.f);
    float room = AvailableHeight();
    if (room <= 0)
        room = 900;
    return std::min(room, picking ? 713.f : std::max(320.f, natural));
}

void QuickPanel::ResizeReference() {
    if (!Reference95() || !Visible())
        return;
    float target = ReferenceHeight();
    if (heightMotion.Moving() && std::abs(heightMotion.to - target) < .5f)
        return;
    if (std::abs(height - target) < .5f) {
        FrameClock::Instance().Stop(&heightMotion);
        heightMotion = Tween{};
        return;
    }
    if (!style::Animations()) {
        FrameClock::Instance().Stop(&heightMotion);
        heightMotion = Tween{};
        Replace();
        return;
    }
    heightMotion.value = height;
    heightMotion.Start(target, .3, 1);
    FrameClock::Instance().Run(&heightMotion, [this](double seconds) {
        if (!Visible())
            return false;
        heightMotion.Step(seconds);
        PlaceAgain();
        RenderSoon();
        return heightMotion.Moving();
    });
}

}  // namespace otb
