#pragma once
#include <windows.h>

#include <memory>
#include <vector>

#include "shell/AppWindows.h"

// The taskbar's windows, read on a thread of its own: listing them asks every window and its process, and a slow one of
// those would hold up the interface. The process behind a window is asked once, so a list read on the spot (Alt+Tab,
// Start, menus) only looks at what is new.
namespace otb::window_table {

using List = std::shared_ptr<const std::vector<AppWindow>>;

// The newest list; the first call reads it itself.
List Latest();
// Reads the windows again soon and then posts `message` to `target`. Requests made meanwhile are answered together. The
// list is another object only when something in it changed.
void Request(HWND target, UINT message);
// Before the app ends; later requests do nothing.
void Stop();

// What the process behind `window` is, remembered for as long as the window lives. Any thread.
ProcessFacts Facts(HWND window, DWORD process);
bool SelfTest();

}  // namespace otb::window_table
