#pragma once
#include "activity/ClockControls.h"

namespace otb::clock_command {
struct Result {
    clock_controls::Target target;
    clock_controls::Action action = clock_controls::Action::Pause;
    bool ok = false;
};
// WM_APP + 1 (kScanMessage) and WM_APP + 2 (kLiveMessage) are used by Activities.cpp on the same host window.
constexpr UINT kResult = WM_APP + 3;
bool Submit(HWND receiver, const clock_controls::Target& target, clock_controls::Action action);
bool Take(Result& result);
void Shutdown();
}  // namespace otb::clock_command
