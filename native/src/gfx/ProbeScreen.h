#pragma once
#include <windows.h>

namespace otb::probe_screen {
// What the pictures of a check are taken from, in screen coordinates. On the desktop the displays show it is the screen
// itself. Checks that run side by side have a desktop of their own, whose screen is black: there it is put together from
// what each window drew. Windows gives no transparency with that: a clear part is black and covers what lies under it, and
// blur behind glass is missing. Good to look at, not to judge.
HDC Open();
void Close(HDC picture);

// The screen, for a check that judges its pixels; let go with ReleaseDC. On a desktop that is not shown they are all black,
// and a check could pass without having seen anything: the program ends there with this code instead.
constexpr int kNotShown = 86;
HDC Read();
}  // namespace otb::probe_screen
