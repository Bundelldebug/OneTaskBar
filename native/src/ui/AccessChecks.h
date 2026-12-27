#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace otb::access {

// For the checks: what a screen reader gets from one of the app's own windows, asked from another thread as another
// program would. With `press` the part of that name is pressed when all is read. `pump` keeps the window answering.
struct Heard {
    std::vector<std::pair<std::wstring, RECT>> parts;
    bool pressed = false, focus = false;
};
Heard Listen(HWND window, const std::wstring& press, const std::function<void(int)>& pump);

}  // namespace otb::access
