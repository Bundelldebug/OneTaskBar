#include "dock/CompanionFullscreen.h"

#include <dwmapi.h>
#include <cwchar>

namespace otb {
bool companion_fullscreen::CoversMonitor(HWND window, HMONITOR monitor, bool allowOwnProcess) {
    if (!window || !monitor || !IsWindowVisible(window) || IsIconic(window) || GetAncestor(window, GA_ROOT) != window) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!allowOwnProcess && pid == GetCurrentProcessId()) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, ARRAYSIZE(name));
    if (wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0 ||
        wcscmp(name, L"Shell_TrayWnd") == 0 || wcscmp(name, L"Shell_SecondaryTrayWnd") == 0) return false;
    MONITORINFO screen{sizeof(screen)};
    if (!GetMonitorInfoW(monitor, &screen)) return false;
    const auto covers = [&](const RECT& r) {
        const auto& m = screen.rcMonitor;
        return !IsRectEmpty(&r) && r.left <= m.left + 1 && r.top <= m.top + 1 &&
               r.right >= m.right - 1 && r.bottom >= m.bottom - 1;
    };
    RECT client{}, frame{};
    if (!GetClientRect(window, &client)) return false;
    POINT topLeft{client.left, client.top}, bottomRight{client.right, client.bottom};
    if (!ClientToScreen(window, &topLeft) || !ClientToScreen(window, &bottomRight)) return false;
    if (!covers({topLeft.x, topLeft.y, bottomRight.x, bottomRight.y})) return false;
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) &&
        !GetWindowRect(window, &frame)) return false;
    return covers(frame);
}
}  // namespace otb
