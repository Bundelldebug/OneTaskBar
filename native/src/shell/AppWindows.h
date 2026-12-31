#pragma once
#include <windows.h>

#include <functional>

#include <string>
#include <vector>

namespace otb {

// A window the taskbar shows, with what identifies its app.
struct AppWindow {
    HWND handle = nullptr;
    std::wstring title, appId, executable;
    unsigned long long started = 0;  // process creation time (FILETIME ticks), 0 when unknown
};

// What does not change while a process lives; empty when it cannot be asked.
struct ProcessFacts {
    std::wstring executable, appId;
    unsigned long long started = 0;
};
ProcessFacts ReadProcessFacts(DWORD process);

// The title Windows keeps for a window, read without a message. GetWindowText and GetWindowTextLength send one to a window
// of this process: a worker that asked while the window's thread waited for that worker to end stopped both for good.
std::wstring WindowTitle(HWND window);

// Metadata for one top-level HWND (including a packaged app inside its frame), without enumerating peers.
AppWindow WindowIdentity(HWND window);
bool SameWindowInstance(HWND window, const std::wstring& executable, unsigned long long started);

// The windows that belong on a taskbar, in z-order: visible, not cloaked (other virtual desktops, suspended apps),
// unowned or marked WS_EX_APPWINDOW, not tool windows, titled, and not One TaskBar's own.
// `allDesktops` keeps the windows of other virtual desktops too (cloaked by the shell).
std::vector<AppWindow> ListAppWindows(bool allDesktops = false);
// Asked before a minimised window is restored here. True: the receiver (the media flight) restores it itself, by calling
// ActivateWindow again once its picture has arrived.
inline std::function<bool(HWND)> restoringWindow;
// True when that receiver holds a picture of this window and will restore it its own way.
inline std::function<bool(HWND)> flightHolds;
// Brings a window to the front, restoring it when minimised.
void ActivateWindow(HWND window);
// Opens an app the way Start does: an AppUserModelID through shell:AppsFolder, otherwise the target or executable.
void LaunchApp(const std::wstring& appId, const std::wstring& target, std::function<void(bool)> completed = {});

}  // namespace otb
