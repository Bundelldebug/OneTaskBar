#include "activity/ClockFlight.h"

#include "activity/ClockControls.h"
#include "activity/Activities.h"
#include "launcher/ActivityChips.h"
#include "island/Island.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb::clock_flight {
bool Active() {
    for (const auto& item : activity::List())
        if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) return true;
    return false;
}
void Extend(MediaFlight::Hooks& hooks, std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island) {
    auto clockTarget = std::make_shared<HWND>(nullptr);
    const auto media = hooks.media;
    hooks.media = [media](HWND window) { return media(window) || (Active() && clock_controls::Owns(window)); };
    const auto target = hooks.target;
    hooks.targetForWindow = [target, chips, island, clockTarget](HWND window, HMONITOR on, RECT& rect, HWND& owner) {
        *clockTarget = nullptr;
        if (!clock_controls::Owns(window)) return target(on, rect, owner);
        if (auto* top = island(); top && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaFlightToIsland"].Bool(true) && top->ClockFlightTarget(on, rect)) {
            owner = top->Handle();
            *clockTarget = owner;
            return true;
        }
        for (auto* each : chips()) {
            if (each && each->FlightTarget(on, rect)) {
                owner = each->Handle();
                *clockTarget = owner;
                return true;
            }
        }
        return false;
    };
    const auto receive = hooks.receive;
    hooks.receive = [receive, chips, clockTarget](double progress, POINT from) {
        if (!*clockTarget) {
            receive(progress, from);
            return;
        }
        for (auto* each : chips())
            if (each && each->Handle() == *clockTarget) each->FlightBump(progress);
        if (progress < 0) *clockTarget = nullptr;
    };
}
}  // namespace otb::clock_flight
