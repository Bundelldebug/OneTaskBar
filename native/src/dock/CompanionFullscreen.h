#pragma once
#include <windows.h>

namespace otb::companion_fullscreen {
// True only when both frame and actual client cover this monitor. Handles
// borderless F11 without mistaking maximized resize shadows for fullscreen.
bool CoversMonitor(HWND window, HMONITOR monitor, bool allowOwnProcess = false);
}
