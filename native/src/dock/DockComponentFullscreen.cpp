#include "dock/DockDisplays.h"

#include <algorithm>
#include <dwmapi.h>

namespace otb {
HWND DockDisplays::ExternalWindow(HWND window) {
    DWORD pid = 0;
    if (window) GetWindowThreadProcessId(window, &pid);
    return pid && pid != GetCurrentProcessId() ? window : nullptr;
}

bool DockDisplays::Passing(HWND window) {
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return true;
    wchar_t name[64]{};
    GetClassNameW(window, name, ARRAYSIZE(name));
    return wcscmp(name, L"Windows.UI.Core.CoreWindow") == 0 || wcscmp(name, L"XamlExplorerHostIslandWindow") == 0;
}

bool DockDisplays::CoversComponent(HWND window, HMONITOR monitor) {
    if (!window || !IsWindowVisible(window) || IsIconic(window) || MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != monitor) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    // A normal maximized captioned window still allows floating components. Borderless maximize can be true fullscreen.
    if ((style & WS_CAPTION) && (style & WS_MAXIMIZE)) return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, ARRAYSIZE(name));
    if (wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0 || wcscmp(name, L"Shell_TrayWnd") == 0) return false;
    RECT box{};
    MONITORINFO screen{sizeof(screen)};
    if (!GetWindowRect(window, &box) || !GetMonitorInfoW(monitor, &screen)) return false;
    auto covers = [&screen](const RECT& area) {
        return area.left <= screen.rcMonitor.left && area.top <= screen.rcMonitor.top && area.right >= screen.rcMonitor.right &&
               area.bottom >= screen.rcMonitor.bottom;
    };
    if (!covers(box)) return false;
    if ((style & WS_CAPTION) != WS_CAPTION) return true;
    // A game in a window as large as the screen: its frame reaches past the edges, its picture does not cover them.
    RECT client{};
    if (!GetClientRect(window, &client)) return false;
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&client), 2);
    return covers(client);
}

void DockDisplays::RefreshComponentFullscreen(HWND foreground) {
    auto refresh = [&](Dock& dock, NowBar& bar) {
        if (dock.displayApps) return;  // These hosts already receive appbar fullscreen notifications.
        const bool full = CoversComponent(foreground, dock.Monitor());
        if (dock.concealedFull == full) return;
        dock.Conceal(full, dock.concealedTray);
        bar.Conceal(full || dock.concealedTray);
    };
    refresh(primary, media);
    for (auto& entry : others) refresh(*entry.dock, *entry.media);
}

void DockDisplays::WatchComponents() {
    const bool needed = !primary.displayApps || std::any_of(others.begin(), others.end(), [](const auto& entry) { return !entry.dock->displayApps; });
    if (!needed) {
        if (componentForeground) UnhookWinEvent(componentForeground);
        componentForeground = nullptr;
        return;
    }
    if (!componentForeground) componentForeground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ComponentForeground, 0, 0, WINEVENT_OUTOFCONTEXT);
    RefreshComponentFullscreen(ExternalWindow(GetForegroundWindow()));
}
void CALLBACK DockDisplays::ComponentForeground(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (active && window && object == OBJID_WINDOW && child == 0) active->RefreshComponentFullscreen(ExternalWindow(window));
}
}  // namespace otb
