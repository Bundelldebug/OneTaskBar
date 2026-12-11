#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace otb {

// The Windows Clock app's timers and stopwatch, read from the app's own settings (an app hive, opened read-only and
// closed at once). Nothing is ever written there: starting, pausing and resetting stay in the Clock app.
namespace clock_app {

struct Alarm {
    int hour=0, minute=0;
    std::wstring name;
    bool operator==(const Alarm&) const = default;
};

struct State {
    bool alarmsRead = false;
    std::vector<Alarm> enabledAlarms;
    bool timer = false, timerRunning = false;
    std::wstring timerId, timerName;
    long long duration = 0, remaining = 0, timerStart = 0;  // 100 ns units; the start is a UTC FILETIME, 0 while paused
    bool watch = false, watchRunning = false;
    long long elapsed = 0, watchStart = 0;
};

// The Clock app's settings file; empty on a test data folder unless ONETASKBAR_CLOCK_FILE names one.
std::wstring File();
// False when there is no file or it cannot be opened just now (`state` is left as it was).
bool Read(const std::wstring& file, State& state);
void Open();

// For --activity-test: writes a hive of the same shape (never the Clock app's own file).
bool WriteSample(const std::wstring& file, const State& state);

}  // namespace clock_app
}  // namespace otb
