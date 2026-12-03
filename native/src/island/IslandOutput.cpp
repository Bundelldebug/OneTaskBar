#include "island/Island.h"
#include "launcher/ActivityOrigin.h"
#include "gfx/FrameClock.h"

namespace otb {
Bud Island::OutputOrigin() {
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    const float scale = surface.Scale();
    const auto card = squircled && Expanded() ? MainCardBox(current) : current;
    const RECT source{window.left + LONG(card.left * scale), window.top + LONG(card.top * scale),
                      window.left + LONG(card.right * scale), window.top + LONG(card.bottom * scale)};
    if (!outputOrigin) outputOrigin = std::make_unique<ActivityOrigin>([this](float progress) {
        surface.SetPresentation(progress < 0 ? 1.f : 1.f - progress, progress < 0);
        if (progress >= 0) {
            FrameClock::Instance().Stop(this);
            WatchOrder(false);
        } else {
            Rearrange();
            if (!spring.AtRest()) FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
            Render();
            WatchOrder(Expanded());
        }
        UpdateClocks();
    });
    return outputOrigin->From(source, Bud::Attachment::Top);
}
}  // namespace otb
