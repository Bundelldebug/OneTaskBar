#pragma once
#include <windows.h>

namespace otb::activation {
// An explicit user switch: normalize hosted/owned windows, raise without changing bounds/topmost policy,
// restore content focus and recheck once after the Alt-up dispatch. No synthetic keys or registry changes.
HWND Root(HWND window);
HWND Target(HWND window);
HWND Content(HWND window);
HWND ResponseTarget(HWND window);
bool ForegroundIs(HWND window);
void CancelMenu(HWND window);
bool Try(HWND window, bool restore = true);
void Request(HWND window);
void Shutdown();
bool Pending();
unsigned AttachedQueues();
bool Check();
}
