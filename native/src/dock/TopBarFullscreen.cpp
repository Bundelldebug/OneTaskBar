#include "dock/CompanionFullscreen.h"
#include "dock/TopBar.h"
#include "dock/MediaDrop.h"
#include "dock/LiveActivityDrop.h"

#include "core/ThreadLocal.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"

namespace otb {
namespace {
ThreadLocal<TopBar*> fullscreenWatcher;
}

void CALLBACK TopBar::FullscreenEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    const auto watch = fullscreenWatcher.Peek();
    if (!watch || !*watch || !window) return;
    auto& owner = **watch;
    if (hook != owner.fullscreenFront && hook != owner.fullscreenLocation) return;
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (window != GetForegroundWindow() || object != OBJID_WINDOW || child)) return;
    if (!owner.fullscreenQueued)
        owner.fullscreenQueued = PostMessageW(owner.right->Handle(), kFullscreenObserve, 0, 0) != FALSE;
}

void TopBar::WatchFullscreenScene() {
    fullscreenWatch = true;
    RefreshFullscreenScene();
}

void TopBar::StopFullscreenHooks() {
    if (fullscreenFront) UnhookWinEvent(fullscreenFront);
    if (fullscreenLocation) UnhookWinEvent(fullscreenLocation);
    fullscreenFront = fullscreenLocation = nullptr;
    fullscreenQueued = false;
    if (auto owner = fullscreenWatcher.Peek(); owner && *owner == this) fullscreenWatcher.Reset();
}

void TopBar::RefreshFullscreenScene() {
    if (!fullscreenWatch) return;
    if (!style::companionBar) {
        const bool managed = fullscreenFront || fullscreenLocation || fullscreenCovered || fullscreenTray || !fullscreenInteractive;
        StopFullscreenHooks();
        if (managed) {
            FrameClock::Instance().Stop(&fullscreenMotion);
            fullscreenCovered = fullscreenTray = false;
            fullscreenMotion.Rest(1);
            Conceal(false);
            ApplyFullscreenScene(false);
        }
        return;
    }
    if (!fullscreenFront && !fullscreenLocation) {
        fullscreenWatcher.Get() = this;
        fullscreenFront = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, FullscreenEvent, 0, 0,
                                         WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        fullscreenLocation = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, FullscreenEvent, 0, 0,
                                            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        ApplyFullscreenScene(concealed);
    }
    ObserveFullscreen(GetForegroundWindow());
}

void TopBar::ObserveFullscreen(HWND window) {
    if (!fullscreenWatch || !style::companionBar || !window) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    // The desktop can briefly send focus to our own menu. It cannot end fullscreen.
    if (!pid || pid == GetCurrentProcessId()) return;
    const auto exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    SetFullscreenScene(!(exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) &&
                       companion_fullscreen::CoversMonitor(window, style::DockMonitor()));
}

void TopBar::SetTraySuppressed(bool shown) {
    if (!style::companionBar) { Conceal(shown); return; }
    if (fullscreenTray == shown) return;
    fullscreenTray = shown;
    FrameClock::Instance().Stop(&fullscreenMotion);
    fullscreenMotion.Rest(shown || fullscreenCovered ? 0 : 1);
    if (fullscreenMotion.value == 0) {
        ApplyFullscreenScene(false);
        Conceal(true);
        ApplyFullscreenScene(true);
    } else {
        Conceal(false);
        ApplyFullscreenScene(false);
    }
}

void TopBar::SetFullscreenScene(bool covered) {
    if (fullscreenCovered == covered) return;
    fullscreenCovered = covered;
    if (covered) CancelCompanionHover(companionHoverHost);
    if (fullscreenTray) return;
    const bool animated = style::Animations();
    if (!covered && concealed) {
        // The source hosts retain zero scene opacity while being positioned.
        Conceal(false);
    }
    fullscreenMotion.Target(!covered, animated);
    StepFullscreenScene(0);
    if (fullscreenMotion.moving && !FrameClock::Instance().Running(&fullscreenMotion))
        FrameClock::Instance().Run(&fullscreenMotion, [this](double seconds) {
            return StepFullscreenScene(companion_motion::UpperDelta(seconds, style::Pace()));
        });
}

bool TopBar::StepFullscreenScene(double seconds) {
    if (fullscreenMotion.moving && !style::Animations()) fullscreenMotion.Rest(fullscreenCovered ? 0 : 1);
    if (seconds > 0) fullscreenMotion.Step(seconds);
    const bool park = fullscreenCovered && !fullscreenMotion.moving;
    ApplyFullscreenScene(false);
    if (park) {
        Conceal(true);
        ApplyFullscreenScene(true);
    }
    return fullscreenMotion.moving;
}

void TopBar::ApplyFullscreenScene(bool parked) {
    const float opacity = std::clamp(float(fullscreenMotion.value), 0.f, 1.f);
    fullscreenInteractive = !fullscreenCovered && !fullscreenTray && !fullscreenMotion.moving && !parked;
    const auto apply = [&](Surface* piece) {
        if (piece) piece->SetScenePresentation(opacity, fullscreenInteractive);
    };
    for (Surface* piece : {left.get(), right.get(), glance.get()}) apply(piece);
    for (auto& wing : fixedWings) apply(wing.get());
    for (auto& satellite : satellites) apply(satellite.face.get());
    SetFinderPresence(opacity, fullscreenInteractive);
    if (drop) drop->SetUpperFullscreenScene(opacity, fullscreenInteractive, parked);
    if (activityDrop) activityDrop->SetUpperFullscreenScene(opacity, fullscreenInteractive, parked);
    if (fullscreenPresentation) fullscreenPresentation(opacity, fullscreenInteractive, parked);
}
}  // namespace otb
