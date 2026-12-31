#include "launcher/NowBar.h"
#include "launcher/ActivityOrigin.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "gfx/Surface.h"
#include "ui/Style.h"

namespace otb {
Bud NowBar::OutputOrigin() {
    const auto screen = Screen();
    const float scale = surface->Scale();
    const RECT source{screen.rcMonitor.left + LONG(current.x * scale), screen.rcMonitor.top + LONG(current.y * scale),
                      screen.rcMonitor.left + LONG((current.x + current.w) * scale), screen.rcMonitor.top + LONG((current.y + current.h) * scale)};
    if (!outputOrigin) outputOrigin = std::make_unique<ActivityOrigin>([this](float progress) {
        surface->SetPresentation(progress < 0 ? 1.f : 1.f - progress, progress < 0);
        if (progress >= 0) {
            FrameClock::Instance().Stop(this);
            moving = false;
            FrameClock::Instance().Stop(&activity);
            FrameClock::Instance().Stop(&sweep);
            FrameClock::Instance().Stop(&swap);
            swap = 1;
            FrameClock::Instance().Stop(&waveFrames);
            FrameClock::Instance().Stop(&leaveTime);
            FrameClock::Instance().Stop(&mediaWidth);
            frame_timer::Stop(surface->Handle(), kTitleTimer);
            titleTimer = false;
            player.Stop(surface->Handle());
            WatchOrder(false);
        } else Refresh();
    });
    return outputOrigin->From(source, style::DockAtTop() || style::DockVertical() ? Bud::Attachment::Top : Bud::Attachment::Bottom);
}

void NowBar::ProbeOutput() {
    if (openOutput) openOutput(OutputOrigin());
}
}  // namespace otb
