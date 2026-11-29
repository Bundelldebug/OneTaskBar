#include "desktop/WidgetScreens.h"

#include <shellscalingapi.h>

#include <algorithm>

namespace otb {

namespace {

BOOL CALLBACK Collect(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto& screens = *reinterpret_cast<std::vector<WidgetScreen>*>(data);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    WidgetScreen screen;
    screen.device = info.szDevice;
    screen.id = L"id:" + screen.device;
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    // The interface path includes the connector, so two identical monitors differ.
    if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME) && device.DeviceID[0]) screen.id = std::wstring(L"id:") + device.DeviceID;
    screen.bounds = info.rcMonitor;
    screen.work = info.rcWork;
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    screen.scale = dpiX / 96.f;
    screen.width = (info.rcWork.right - info.rcWork.left) / screen.scale;
    screen.height = (info.rcWork.bottom - info.rcWork.top) / screen.scale;
    if (info.dwFlags & MONITORINFOF_PRIMARY) screens.insert(screens.begin(), screen);
    else screens.push_back(screen);
    return TRUE;
}

bool Same(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

}  // namespace

std::vector<WidgetScreen> ReadWidgetScreens() {
    std::vector<WidgetScreen> screens;
    EnumDisplayMonitors(nullptr, nullptr, Collect, reinterpret_cast<LPARAM>(&screens));
    return screens;
}

int FindWidgetScreen(const std::vector<WidgetScreen>& screens, const std::wstring& saved) {
    if (saved.empty()) return screens.empty() ? -1 : 0;
    bool identity = saved.rfind(L"id:", 0) == 0;
    for (size_t i = 0; i < screens.size(); ++i)
        if (Same(identity ? screens[i].id : screens[i].device, saved)) return int(i);
    return -1;
}

int WidgetScreenAt(const std::vector<WidgetScreen>& screens, POINT at) {
    int best = 0;
    long nearest = -1;
    for (size_t i = 0; i < screens.size(); ++i) {
        const RECT& r = screens[i].bounds;
        long dx = std::max({r.left - at.x, 0L, at.x - (r.right - 1)}), dy = std::max({r.top - at.y, 0L, at.y - (r.bottom - 1)});
        long distance = dx + dy;
        if (nearest >= 0 && distance >= nearest) continue;
        nearest = distance;
        best = int(i);
    }
    return best;
}

}  // namespace otb
