#pragma once
#include <windows.h>

namespace otb::frame_timer {

// A window's timer that fires with the display's own frames instead of every so many milliseconds: the window gets
// WM_TIMER with this id once a frame, on the frame clock, and none while every display is off. For what moves without
// end while it is shown (bars, waves, running titles). Started again while it runs, it goes on undisturbed.
void Start(HWND window, UINT_PTR id);
void Stop(HWND window, UINT_PTR id);
bool Running(HWND window, UINT_PTR id);

}  // namespace otb::frame_timer
