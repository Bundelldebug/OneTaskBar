#include "ui/Style.h"
#include "custom/Power.h"
#include "custom/Widgets.h"
#include "custom/Look.h"
#include "ui/Loc.h"
#include "ui/BatteryPill.h"

#include <windows.h>

#include <algorithm>
#include <string>

#include "core/Json.h"
#include "gfx/FrameClock.h"
#include "ui/DockLook.h"
#include "shell/Pins.h"
#include "ui/Fluid.h"
#include "ui/Motion.h"
#include "system/SoftwareUpdate.h"

namespace otb {

namespace {
int version = 95;
bool animations = true;
double pace = 1;
bool numbers = false;
bool light = false;
bool dark = false;
bool dockDark = false;
bool panelBackdrop = true;
bool contrast = false;

bool WindowsContrast() {
    HIGHCONTRASTW now{sizeof(now)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(now), &now, 0) && (now.dwFlags & HCF_HIGHCONTRASTON);
}

bool WindowsDark() {
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                     RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return false;
    return value == 0;
}

// Performance.Weak.
bool Weak() {
    static const bool weak = [] {
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        MEMORYSTATUSEX memory{sizeof(memory)};
        bool small = GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys / 1073741824.0 <= 6.2;
        return system.dwNumberOfProcessors <= 4 || small;
    }();
    return weak;
}
bool liquid = false;
float dockZoom = 1;
std::wstring dockDisplay;  // DockMonitor: a device name, or "@primary" / empty
}  // namespace

HMONITOR style::DockMonitor() {
    struct Search {
        const std::wstring* name;
        HMONITOR found;
    } search{&dockDisplay, nullptr};
    if (!dockDisplay.empty() && dockDisplay != L"@primary")
        EnumDisplayMonitors(
            nullptr, nullptr,
            [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
                auto* wanted = reinterpret_cast<Search*>(data);
                MONITORINFOEXW info{};
                info.cbSize = sizeof(info);
                if (!GetMonitorInfoW(monitor, &info) || CompareStringOrdinal(info.szDevice, -1, wanted->name->c_str(), -1, TRUE) != CSTR_EQUAL) return TRUE;
                wanted->found = monitor;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&search));
    return search.found ? search.found : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

namespace {
HMONITOR panelMonitor = nullptr;
}
HMONITOR style::PanelMonitor() {
    MONITORINFO info{sizeof(info)};
    return panelMonitor && GetMonitorInfoW(panelMonitor, &info) ? panelMonitor : DockMonitor();
}
void style::UsePanelMonitor(HMONITOR monitor) { panelMonitor = monitor; }

namespace style {
static void ReadMotionSettings(Json& settings) {
    // Motion.Enabled: the app's setting and Windows' own "animation effects".
    BOOL system = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &system, 0);
    animations = settings["Animations"].Bool(true) && system;
    motion_enabled = animations;
    motion_version = version;
    numbers = settings["SliderValueNumbers"].Bool(false);
    desktopWatts = int(std::clamp(settings["DesktopPowerWatts"].Number(0), 0.0, 9999.0));
    custom::ReloadPower(settings);
    custom::ReloadWidgets(settings);
    custom::ReloadLook(settings);
    fluidMotionMode = std::clamp(int(settings["FluidMotion"].Number(0)), 0, 2);
    fluidPace = std::clamp(settings["FluidMotionSpeed"].Number(100), 50.0, 200.0) / 100.0;
    FrameClock::Instance().SetPace(fluidPace);
    dockSpacing = float(std::clamp(int(settings["DockSpacing"].Number(12)), 0, 16));
    int theme = int(settings["UITheme"].Number(0));
    dark = contrast || theme == 2 || (theme != 1 && WindowsDark());
    int dockTheme = int(settings["DockTheme"].Number(0));
    dockDark = contrast || settings["SeparateDockTheme"].Bool(false) ? dockTheme == 2 || (dockTheme != 1 && WindowsDark()) : dark;
    dock_look::Reload(settings);
    loc::Reload(settings);
    light = settings["LightEffects"].Bool(false) || Weak();
    // FrameRate.Raise: the 60 Hz setting and light effects keep animations at 60.
    FrameClock::Instance().LimitTo60(light || settings["Limit60Hz"].Bool(false));
    panelBackdrop = !light && !contrast && settings["Blur"].Bool(true);
    liquid = panelBackdrop && version >= 95 && (version >= 100 || settings["LiquidGlass"].Bool(false));
    dockZoom = float(std::clamp(settings["DockScalePercent"].Number(100), 60.0, 140.0) / 100);
    if (version >= 100) fluid::Reload(settings);
}
}  // namespace style

void style::Reload() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // PreferenceData: UIVersion defaults to 85.
    version = update::EffectiveUi(int(settings["UIVersion"].Number(85)));
    contrast = settings["HighContrast"].Bool(false) || WindowsContrast();
    if (contrast) version = std::min(version, 95);  // the Fluid field is all light and colour
    companionBar = settings["CompanionTopBar"].Bool(false);
    dexStyle = !companionBar && version >= 95 && settings["DexDesktop"].Bool(false);
    dockEdge = dexStyle || companionBar ? 3 : std::clamp(int(settings["DockEdge"].Number(3)), 0, 3);
    dockAlignLeft = settings["DockAlignLeft"].Bool(false);
    const float topBand = companionBar ? 48.f : dexStyle ? (version == 95 ? 26.f : 36.f) : settings["TopStatusBar"].Bool(false) ? 26.f : 0.f;
    dockInset = std::max(topBand, !companionBar && settings["DynamicIsland"].Bool(false) ? 32.f : 0.f);
    dockDisplay = settings["DockMonitor"].String();
    pace = version >= 100 ? std::clamp(settings["FluidSpeedPercent"].Number(100), 50.0, 200.0) / 100 : 1;
    ReadMotionSettings(settings);
}

int style::Version() { return version; }
bool style::LiquidBackdrop(bool dock, float& blur, float& saturation) {
    // The Fluid UI's field is see-through, so what is behind is always blurred well under it.
    bool fluid = version >= 100;
    if (!liquid && !fluid) return false;
    // the Fluid dock pieces stay on the compositor's own blur (saturation lift only) and the panels take a
    // lighter extra blur; 14 / 22 under every piece kept the GPU busy whenever anything moved behind.
    blur = fluid ? (dock ? 0.f : 10.f) : dock ? 6.f : 8.f;
    saturation = fluid ? 1.35f : 1.35f;
    return true;
}
bool style::Glass95() { return version >= 95; }
bool style::Fluid() { return version >= 100; }
bool style::FluidMotion() { return update::FluidAvailable() && (fluidMotionMode == 1 || (fluidMotionMode == 0 && Fluid())); }
bool style::Animations() { return animations; }
double style::Pace() { return pace; }
bool style::Light() { return light; }
bool style::PanelBackdrop() { return panelBackdrop; }
bool style::Dark() { return dark; }
bool style::Contrast() { return contrast; }
bool style::Day() { return Fluid() && !dark; }
bool style::DockDark() { return dockDark; }
bool style::ValueNumbers() { return numbers; }
float style::DockZoom() { return dockZoom; }
void style::ProbeDockZoom(float zoom) { dockZoom = zoom; }

}  // namespace otb
