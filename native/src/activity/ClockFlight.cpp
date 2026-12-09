#include "activity/ClockFlight.h"
#include "activity/ClockControls.h"
#include "launcher/ActivityChips.h"
#include "island/Island.h"
#include "dock/Dock.h"
#include "core/Json.h"
#include "shell/Pins.h"
#include "ui/TouchInput.h"

namespace otb::clock_flight {
namespace {
bool PreferIsland() {
    return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaFlightToIsland"].Bool(true);
}
bool Bound(const activity::Item& item, HWND window) {
    return !item.notice && item.sourceWindow == window && SameWindowInstance(window, item.launchTarget, item.sourceStarted);
}
struct Sources {
    bool clock = false;
    std::vector<activity::Item> windows;
};
}
KeyTarget Targets(std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island, KeyTarget top) {
    return [chips, island, top](const std::wstring& key, HMONITOR on, RECT& rect, HWND& owner) {
        if (key.empty()) return false;
        if (auto* view = island(); view && PreferIsland() && view->ActivityFlightTarget(on, rect, key)) {
            owner = view->Handle();
            return true;
        }
        if (top && top(key, on, rect, owner)) return true;
        for (auto* each : chips()) {
            if (each && each->FlightTarget(on, rect, key)) {
                owner = each->Handle();
                return true;
            }
        }
        return false;
    };
}
void Extend(MediaFlight::Hooks& hooks, std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island,
            KeyTarget keyed, std::function<bool()> hasMedia, std::function<std::vector<activity::Item>()> sources) {
    auto state = std::make_shared<Sources>();
    auto recipient = std::make_shared<HWND>(nullptr);
    hooks.activityChanged = [state, sources] {
        state->clock = false;
        state->windows.clear();
        for (auto& item : sources()) {
            if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) state->clock = true;
            if (item.sourceWindow && item.sourceStarted && !item.launchTarget.empty() && !item.notice)
                state->windows.push_back(std::move(item));
        }
    };
    const auto enabled = hooks.enabled;
    hooks.enabled = [enabled, hasMedia, state] { return (state->clock || !state->windows.empty() || hasMedia()) && enabled(); };
    const auto media = hooks.media;
    hooks.media = [media, state](HWND window) {
        for (const auto& item : state->windows) if (Bound(item, window)) return true;
        return (state->clock && clock_controls::Owns(window)) || media(window);
    };
    const auto target = hooks.target;
    hooks.targetForWindow = [target, media, chips, island, recipient, state, keyed](HWND window, HMONITOR on, RECT& rect, HWND& owner) {
        *recipient = nullptr;
        bool bound = false;
        for (const auto& item : state->windows) {
            if (!Bound(item, window)) continue;
            bound = true;
            if (keyed(activity::Key(item), on, rect, owner)) {
                *recipient = owner;
                return true;
            }
        }
        // Never shrink a hidden/overflowed card's window into some other app's capsule.
        if (bound) return false;
        if (!state->clock || !clock_controls::Owns(window)) return media(window) && target(on, rect, owner);
        if (auto* view = island(); view && PreferIsland() && view->ClockFlightTarget(on, rect)) {
            owner = view->Handle();
            *recipient = owner;
            return true;
        }
        for (auto* each : chips()) {
            if (each && each->FlightTarget(on, rect)) {
                owner = each->Handle();
                *recipient = owner;
                return true;
            }
        }
        return false;
    };
    const auto receive = hooks.receive;
    hooks.receive = [receive, chips, recipient](double progress, POINT from) {
        if (!*recipient) {
            if (receive) receive(progress, from);
            return;
        }
        for (auto* each : chips()) if (each && each->Handle() == *recipient) each->FlightBump(progress);
        if (progress < 0) *recipient = nullptr;
    };
}
bool OpenBound(const activity::Item& item, const KeyTarget& target, bool motion) {
    if (!item.sourceStarted || !item.sourceWindow || item.notice) return false;
    if (!Bound(item, item.sourceWindow)) return true; // Closed or reused HWND. Never choose another window.
    HWND window = item.sourceWindow;
    if (motion && IsIconic(window) && restoringWindow && restoringWindow(window)) return true;
    auto activate = [window, path = item.launchTarget, born = item.sourceStarted] {
        if (SameWindowInstance(window, path, born)) ActivateWindow(window);
    };
    if (motion && openingApp && GetForegroundWindow() != window) {
        POINT at{};
        input::PointerPosition(&at);
        RECT from{};
        HWND owner = nullptr;
        if (target(activity::Key(item), MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), from, owner)) {
            Pin pin{activity::Key(item), item.title, item.appId, item.launchTarget, item.launchTarget};
            if (openingApp(pin, from, window, activate)) return true;
        }
    }
    activate();
    return true;
}
}  // namespace otb::clock_flight
