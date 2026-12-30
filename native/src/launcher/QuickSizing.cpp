#include "launcher/QuickPanel.h"

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"
#include "ui/QuickLook.h"
#include "ui/Style.h"

namespace otb {

bool QuickPanel::AutoHeight() const {
    if (style::Version() < 90)
        return false;
    Json settings;
    data::Load(L"settings.json", settings);
    return settings[prefs::kQuickAutoHeight].Bool(prefs::QuickAutoHeight(style::Version()));
}

float QuickPanel::ReferenceHeight() const {
    int rows = 0;
    for (const auto& slot : Presented())
        rows = std::max(rows, slot.y + slot.rows);
    const float top = Reference95() && editing ? kEditorTop : kHeaderTop + kHeaderHeight + HeaderGap() + (editing ? kHintHeight : 0);
    const float bottom = Reference95() && editing ? kEditorBottom : kFooterGap + kFooter + kBottom;
    float natural = top + std::max(0.f, rows * (quick_look::kControl + quick_look::kGap) - quick_look::kGap) + bottom;
    float room = AvailableHeight();
    const float wanted = picking ? kHeight : std::max(kLeast, natural);
    return room > 0 ? std::min(room, wanted) : wanted;  // no display to measure yet
}

void QuickPanel::ResizeReference() {
    if (!AutoHeight() || !Visible())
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
