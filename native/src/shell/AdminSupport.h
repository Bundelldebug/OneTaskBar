#pragma once
#include <windows.h>

#include <string>

// C# AdminMode / AdminHelper. Windows keeps a normal program from switching to, restoring or watching the keys of an
// administrator window, so a small elevated helper does that while this app stays normal (it keeps its notification
// access). Turning it on or off asks Windows for consent once. The helper is a copy of this program kept in Program
// Files, where only an administrator can replace it, and started by its own on-demand task.
namespace otb::admin {

// The helper's keys arrive at the app's control window as this message: wParam the key, lParam the Key bits; the answer
// is Answer bits. Three generations of helpers are in use: the first knows only Alt+Tab, the second reports the Windows
// key but cannot send keys, the third sends for bits 4 and 8. None of them sets kCanSend, so nothing may be kept from
// Windows on their word.
constexpr UINT kRemoteKey = WM_APP + 94;
enum Key { kDown = 1, kAlt = 2, kShift = 4, kControl = 8, kWin = 16, kCanSend = 32 };
enum Answer {
    kSwallow = 1,
    kSwitcherUp = 2,
    kSendWinUp = 4,   // send the unused key, then the Windows key's release
    kSendMask = 8,    // send the unused key
    kWithheld = 16,   // the Windows key is down but Windows was not told: every key is wanted
    kSendChord = 32,  // send the Windows key down, then this key
};

// Whether the helper's task is there (read once and after a change).
bool Registered();
// The helper that runs is of an earlier version; Set(true) replaces it.
bool Outdated();
// Turns the support on or off and returns what to tell the user. Blocks while Windows asks: use a worker.
std::wstring Set(bool on);
// Asks once whether to replace an earlier helper; a no is kept until the next helper version.
void OfferUpdate();
// Starts the helper if the support is on and it is not running (at most once in 30 s), and asks it to leave.
void EnsureRunning();
void Quit();

bool Elevated(HWND window);
// True when `window` is an administrator window and the helper brought it forward / minimised it.
bool Activate(HWND window);
bool Minimize(HWND window);
// Over an administrator window (a game) Windows can refuse this app the foreground: then the helper brings `window`
// forward. True when it did, or when it already is in front.
bool Front(HWND window);
// Whether Alt is held, which this process cannot read from under an administrator window.
bool AltHeld();
// WM_CLOSE; for an administrator window that refuses it the helper sends it, or, without the helper, a Windows permission
// prompt (C# ElevatedWindows).
void Close(HWND window);

// The processes started from the command line: --admin-helper, --admin-elevate on|off, --admin-register on|off <sid>.
int RunHelper();
void RunElevate(const std::wstring& commandLine);
int RunRegister(const std::wstring& commandLine);

}  // namespace otb::admin
