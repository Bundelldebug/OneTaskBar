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

// The windows that belong on a taskbar, in z-order: visible, not cloaked (other virtual desktops, suspended apps),
// unowned or marked WS_EX_APPWINDOW, not tool windows, titled, and not One TaskBar's own.
// `allDesktops` keeps the windows of other virtual desktops too (cloaked by the shell).
std::vector<AppWindow> ListAppWindows(bool allDesktops = false);
// Told before a minimised window is restored here (the media flight covers its place first).
inline std::function<void(HWND)> restoringWindow;
// Brings a window to the front, restoring it when minimised.
void ActivateWindow(HWND window);
// Opens an app the way Start does: an AppUserModelID through shell:AppsFolder, otherwise the target or executable.
void LaunchApp(const std::wstring& appId, const std::wstring& target);

}  // namespace otb
