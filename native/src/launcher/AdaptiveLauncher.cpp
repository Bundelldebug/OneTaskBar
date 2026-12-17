#include "launcher/AdaptiveLauncher.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include <algorithm>
#include <cmath>

namespace otb {
AdaptiveLauncher::~AdaptiveLauncher() { EndLayout(); }

void AdaptiveLauncher::EndLayout() {
    FrameClock::Instance().Stop(&resize);
    resize = Tween{};
}

D2D1_SIZE_F AdaptiveLauncher::Preferred() {
    if (!resize.Moving()) return NaturalSize();
    return D2D1::SizeF(from.width + (to.width - from.width) * resize.value,
                       from.height + (to.height - from.height) * resize.value);
}

void AdaptiveLauncher::Refit() {
    if (!Visible()) return;
    auto target = NaturalSize();
    target.height = std::min(AvailableHeight(), target.height);
    auto same = [&](D2D1_SIZE_F size) {
        return std::abs(size.height - target.height) < .5f && std::abs(size.width - target.width) < .5f;
    };
    if (resize.Moving() && same(to)) {
        Render();
        return;
    }
    FrameClock::Instance().Stop(&resize);
    resize = Tween{};
    from = D2D1::SizeF(width, height);
    to = target;
    if (same(from)) {
        Render();
        return;
    }
    if (!style::Animations()) {
        Replace();
        return;
    }
    resize.value = 0;
    resize.Start(1, .28, 1);
    FrameClock::Instance().Run(&resize, [this](double dt) {
        if (!Visible()) return false;
        if (Arrived() < 0) return true;
        resize.Step(dt * style::Pace());
        Replace();
        return resize.Moving();
    });
}

}
