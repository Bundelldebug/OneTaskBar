#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace otb::clock_controls {
enum class Action { Pause, Resume, Reset, Lap };
struct Target {
    bool stopwatch = false;
    std::wstring id, label;
    double seconds = 0;
};
struct Control {
    std::wstring id, name, context, group;
    int type = 0;
    bool enabled = false;
};
bool Owns(HWND window);
std::vector<Control> Inspect(HWND window);
bool InspectReal();
HWND Window();
int Pick(const std::vector<Control>& controls, const Target& target, Action action);
bool Invoke(HWND window, const Target& target, Action action, HANDLE stop = nullptr, bool fixture = false);
bool Check();
}  // namespace otb::clock_controls
