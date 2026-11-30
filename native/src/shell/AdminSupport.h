#pragma once
#include <windows.h>

#include <string>

// C# AdminMode / AdminHelper. Windows keeps a normal program from switching to, restoring or watching the keys of an
// administrator window, so a small elevated helper does that while this app stays normal (it keeps its notification
// access). Turning it on or off asks Windows for consent once. The helper is a copy of this program kept in Program
// Files, where only an administrator can replace it, and started by its own on-demand task.
namespace otb::admin {

// The helper's keys arrive at the app's control window as this message: wParam the key, lParam the Key bits; the answer
// is bit 0 swallow the key, bit 1 the switcher is up.
constexpr UINT kRemoteKey = WM_APP + 94;
enum Key { kDown = 1, kAlt = 2, kShift = 4, kControl = 8, kWin = 16 };

// Whether the helper's task is there (read once and after a change).
bool Registered();
// Turns the support on or off and returns what to tell the user. Blocks while Windows asks: use a worker.
std::wstring Set(bool on);
// Starts the helper if the support is on and it is not running (at most once in 30 s), and asks it to leave.
void EnsureRunning();
void Quit();

bool Elevated(HWND window);
// True when `window` is an administrator window and the helper brought it forward / minimised it.
bool Activate(HWND window);
bool Minimize(HWND window);
// WM_CLOSE; an administrator window that refuses it is closed through a Windows permission prompt (C# ElevatedWindows).
void Close(HWND window);

// The processes started from the command line: --admin-helper, --admin-elevate on|off, --admin-register on|off <sid>.
int RunHelper();
void RunElevate(const std::wstring& commandLine);
int RunRegister(const std::wstring& commandLine);

}  // namespace otb::admin
