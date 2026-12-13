#include "activity/ClockFlight.h"
#include "activity/ClockControls.h"
#include <algorithm>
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
KeyTarget Targets(std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island, KeyTarget top, bool nearestPress) {
    return [chips, island, top, nearestPress](const std::wstring& key, HMONITOR on, RECT& rect, HWND& owner) {
        if (key.empty()) return false;
        // For an explicit press, choose the visible instance nearest that press, not a duplicate on the opposite bar.
        // For a minimize, honor the configured island/top/dock order without reading the pointer.
        POINT press{};
        if (nearestPress) input::PointerPosition(&press);
        double best = -1;
        auto consider = [&](HWND window, const RECT& b) {
            const double dx = (std::max)({0L, b.left - press.x, press.x - b.right});
            const double dy = (std::max)({0L, b.top - press.y, press.y - b.bottom});
            const double distance = dx * dx + dy * dy;
            if (best < 0 || distance < best) {
                rect = b;
                owner = window;
                best = distance;
            }
            return !nearestPress || best == 0;
        };
        RECT bounds{};
        HWND surface = nullptr;
        if (auto* view = island(); view && (nearestPress || PreferIsland()) && view->ActivityFlightTarget(on, bounds, key) &&
            consider(view->Handle(), bounds)) return true;
        if (top && top(key, on, bounds, surface) && consider(surface, bounds)) return true;
        for (auto* each : chips()) {
            if (each && each->FlightTarget(on, bounds, key) && consider(each->Handle(), bounds)) return true;
        }
        return best >= 0;
    };
}
static void ResolveClockOwner(auto& hooks, auto& chips, auto& island, auto& keyed, auto& state, auto& recipient) {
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
    ResolveClockOwner(hooks, chips, island, keyed, state, recipient);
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
bool OpenBound(const activity::Item& item, const KeyTarget& target, bool motion, const RestoreFrom& restoreFrom) {
    if (!item.sourceStarted || !item.sourceWindow || item.notice) return false;
    if (!Bound(item, item.sourceWindow)) return true; // Closed or reused HWND. Never choose another window.
    HWND window = item.sourceWindow;
    auto activate = [window, path = item.launchTarget, born = item.sourceStarted] {
        if (SameWindowInstance(window, path, born)) ActivateWindow(window);
    };
    if (motion && (IsIconic(window) || GetForegroundWindow() != window)) {
        POINT at{};
        input::PointerPosition(&at);
        RECT from{};
        HWND owner = nullptr;
        if (target(activity::Key(item), MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), from, owner)) {
            if (IsIconic(window) && restoreFrom && restoreFrom(window, from, owner)) return true;
            if (openingApp && !(IsIconic(window) && flightHolds && flightHolds(window))) {
                Pin pin{activity::Key(item), item.title, item.appId, item.launchTarget, item.launchTarget};
                if (openingApp(pin, from, window, activate)) return true;
            }
        }
    }
    activate();
    return true;
}
}  // namespace otb::clock_flight
