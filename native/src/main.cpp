#include <windows.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <objbase.h>
#include <roapi.h>

#include <cstdio>
#include <memory>
#include <string>

#include <filesystem>
#include <fstream>
#include "ui/Loc.h"
#include "custom/PrismOverride.h"
#include "custom/Look.h"
#include "custom/ClipboardPanel.h"
#include "custom/LiveSources.h"
#include "custom/InputIndicator.h"
#include "custom/Power.h"
#include "custom/FirstRun.h"
#include "custom/CrashLog.h"
#include "core/Log.h"
#include "shell/WindowActivation.h"
#include "gfx/FrameClock.h"
#include "gfx/FramePressureChecks.h"
#include "gfx/FramePacer.h"
#include "gfx/Surface.h"
#include "gfx/Graphics.h"
#include "gfx/WinComp.h"
#include "ui/TouchChecks.h"
#include "ui/IconShape.h"
#include "dock/TrayPanel.h"
#include "dock/FullscreenBand.h"
#include "core/ThreadLocalChecks.h"
#include "dock/DockDisplays.h"
#include "desktop/FullscreenMedia.h"
#include "desktop/MediaFlight.h"
#include "system/TrayIcons.h"
#include "dock/Dock.h"
#include "dock/TopBar.h"
#include "dock/StatusSurfaceRoute.h"
#include "dock/CompanionHomeContent.h"
#include <string_view>
#include "ui/MediaLogo.h"
#include "ui/MediaCard.h"
#include "settings/IconStudio.h"
#include "settings/SettingsChecks.h"
#include "settings/SettingsProbe.h"
#include "settings/SettingsWindow.h"
#include "settings/SettingsActions.h"
#include "system/SoftwareUpdate.h"
#include "system/WallpaperPreset.h"
#include "search/SettingsCatalog.h"
#include "shell/AdminSupport.h"
#include "shell/DesktopMenuEntry.h"
#include "shell/Maintenance.h"
#include "shell/OutsideRun.h"
#include "shell/AppControl.h"
#include "shell/Takeover.h"
#include "PanelProbe.h"
#include "launcher/AppMenu.h"
#include "launcher/AppDrawer.h"
#include "launcher/CalendarPanel.h"
#include "launcher/DetailPanel.h"
#include "launcher/Hud.h"
#include "launcher/Overview.h"
#include "ui/Draw.h"
#include "launcher/Switcher.h"
#include "launcher/QuickModel.h"
#include "launcher/QuickToggles.h"
#include "system/NotificationActivation.h"
#include "system/NotificationCenterRoute.h"
#include "system/OsdGate.h"
#include "system/ToastGate.h"
#include "launcher/BudsPopup.h"
#include "launcher/NoticeBanners.h"
#include "system/BudsWatcher.h"
#include "system/OutputDevices.h"
#include "system/CatalogRefresh.h"
#include "launcher/NoticePanel.h"
#include "launcher/LaunchBloom.h"
#include "launcher/NowBar.h"
#include "launcher/ActivityChips.h"
#include "activity/Activities.h"
#include "activity/ClockControls.h"
#include "activity/ClockFlight.h"
#include "desktop/DesktopWidgets.h"
#include "search/RecentApps.h"
#include "shell/DataStore.h"
#include "shell/AppWindows.h"
#include "shell/SamsungSelect.h"
#include "shell/PackageIdentity.h"
#include "shell/LogonTask.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"
#include "shell/PhoneCompanion.h"
#include "shell/StartData.h"
#include "island/Island.h"
#include "launcher/StashPanel.h"
#include "activity/OrielActivities.h"
#include "dock/BarWidgets.h"
#include "search/SearchCommand.h"
#include "ui/PillLook.h"
#include "shell/Icons.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"

using namespace otb;

namespace {

const wchar_t* kInstance = L"Local\\OneTaskBar.Native";
const wchar_t* kIslandTitle = L"One TaskBar · island";

double ProcessCpuMs() {
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto value = [](const FILETIME& f) { return (ULONGLONG(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10000.0; };
    return value(kernel) + value(user);
}

COLORREF ScreenPixel(int x, int y) {
    HDC screen = GetDC(nullptr);
    COLORREF color = GetPixel(screen, x, y);
    ReleaseDC(nullptr, screen);
    return color;
}

// Screen point of a DIP position inside the island window.
POINT IslandPoint(const Island& island, float x, float y) {
    RECT window;
    GetWindowRect(island.Handle(), &window);
    return POINT{window.left + LONG(x * island.Scale()), window.top + LONG(y * island.Scale())};
}

struct ProbeResult {
    std::string text;
    bool passed = true;
    void Check(bool value, const std::string& name) {
        if (!value) passed = false;
        text += "\"" + name + "\":" + (value ? "true" : "false") + ",";
    }
};

// A self-check of the native path on the real desktop: the island must actually be on screen in the expected
// colours, and the process must stay asleep while nothing moves.
void RunProbe(Island& island) {
    ProbeResult result;
    auto pump = [](DWORD milliseconds) {
        DWORD until = GetTickCount() + milliseconds;
        while (GetTickCount() < until) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (FrameClock::Instance().Active()) {
                FrameClock::Instance().Tick();
                FramePacer::Instance().Wait();
            } else {
                Sleep(5);
            }
        }
    };
    pump(400);
    auto idle = island.Shape();
    POINT middle = IslandPoint(island, (idle.left + idle.right) / 2, (idle.top + idle.bottom) / 2);
    COLORREF idleColor = ScreenPixel(middle.x, middle.y);
    result.Check(GetRValue(idleColor) < 30 && GetGValue(idleColor) < 30 && GetBValue(idleColor) < 30, "idlePillIsBlackOnScreen");
    int framesBefore = FrameClock::Instance().Frames();
    island.ShowVolume(42, false);
    pump(700);
    auto wide = island.Shape();
    result.Check(wide.right - wide.left > 150, "volumeWidensThePill");
    result.Check(FrameClock::Instance().Frames() - framesBefore >= 20, "animationRanFrames");
    POINT tile = IslandPoint(island, wide.left + 49, (wide.top + wide.bottom) / 2);
    COLORREF tileColor = ScreenPixel(tile.x, tile.y);
    result.Check(GetRValue(tileColor) > 180 && GetGValue(tileColor) > 180, "volumeBarFilled");
    island.ShowCharge(77);
    pump(700);
    auto charge = island.Shape();
    tile = IslandPoint(island, charge.left + 49, (charge.top + charge.bottom) / 2);
    tileColor = ScreenPixel(tile.x, tile.y);
    result.Check(GetBValue(tileColor) > 180 && GetRValue(tileColor) < 120, "chargeBarBlue");
    pump(3400);
    result.Check(island.Shape().right - island.Shape().left < 50, "returnsToIdle");
    double cpu = ProcessCpuMs();
    pump(3000);
    double idleCpu = ProcessCpuMs() - cpu;
    // The probe loop itself sleeps in 5 ms steps; anything near a scheduler tick or two is idle.
    result.Check(idleCpu < 40, "idleCpuNearZero");
    // Glass: a squircle of live backdrop blur under a light film, in the middle of the primary display.
    {
        HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(monitor, &info);
        int cx = (info.rcWork.left + info.rcWork.right) / 2, cy = (info.rcWork.top + info.rcWork.bottom) / 2;
        COLORREF before = ScreenPixel(cx, cy);
        Surface glass(L"One TaskBar · glass probe", true, true);
        float scale = glass.Scale();
        int width = int(240 * scale), height = int(140 * scale);
        glass.Place(cx - width / 2, cy - height / 2, width, height);
        auto box = D2D1::RectF(0, 0, 240, 140);
        glass.SetGlassShape(box, 28, true);
        glass.Draw([&](ID2D1DeviceContext* context) {
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(D2D1::ColorF(0x10141C, .55f), brush.Put());
            auto shape = Squircle(box, 28);
            if (shape) context->FillGeometry(shape.Get(), brush.Get());
        });
        glass.Show();
        pump(600);
        COLORREF after = ScreenPixel(cx, cy);
        int change = abs(GetRValue(after) - GetRValue(before)) + abs(GetGValue(after) - GetGValue(before)) + abs(GetBValue(after) - GetBValue(before));
        result.Check(change > 30, "glassPanelIsComposedOnScreen");
        result.text += "\"glassChange\":" + std::to_string(change) + ",";
        glass.Hide();
    }
    int frames = FrameClock::Instance().Frames();
    // Three animations of well under a second each: a paced loop draws a few hundred frames even at 144 Hz, a spinning
    // one draws thousands.
    result.Check(frames < 900, "framesFollowTheDisplay");
    std::string json = "{" + result.text + "\"idleCpuMs3s\":" + std::to_string(idleCpu) + ",\"frames\":" + std::to_string(frames) +
                       ",\"pacer\":\"" + FramePacer::Instance().Method() + "\",\"passed\":" + (result.passed ? "true" : "false") + "}";
    std::wstring path = DataFolder() + L"\\native-probe.json";
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file) {
        std::fwrite(json.data(), 1, json.size(), file);
        std::fclose(file);
    }
    Log("probe", json);
}

// The dock on the real desktop: pins read from the C# data, running windows matched to them, and the apps pill drawn
// on screen over whatever is behind it.
void RunDockProbe(Dock& dock) {
    ProbeResult result;
    DWORD until = GetTickCount() + 1500;
    MSG message;
    while (GetTickCount() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(10);
    }
    size_t pinned = 0, running = 0, windows = 0;
    for (const auto& item : dock.Items()) {
        if (item.pinned) ++pinned;
        if (!item.windows.empty()) ++running;
        windows += item.windows.size();
    }
    result.Check(pinned > 0, "pinsLoadedFromLegacyData");
    result.Check(windows > 0, "runningWindowsFound");
    RECT box;
    GetWindowRect(dock.AppsWindow(), &box);
    COLORREF middle = ScreenPixel(box.left + 4, (box.top + box.bottom) / 2);
    // The film over the blur is dark, so the pill's edge is darker than a light page behind would be.
    result.Check(IsWindowVisible(dock.AppsWindow()) && box.right - box.left > 100, "appsPillOnScreen");
    std::string json = "{" + result.text + "\"pinned\":" + std::to_string(pinned) + ",\"runningItems\":" + std::to_string(running) +
                       ",\"windows\":" + std::to_string(windows) + ",\"edgePixel\":" + std::to_string(unsigned(middle)) +
                       ",\"passed\":" + (result.passed ? "true" : "false") + "}";
    std::wstring path = DataFolder() + L"\\native-dock-probe.json";
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file) {
        std::fwrite(json.data(), 1, json.size(), file);
        std::fclose(file);
    }
    Log("dock-probe", json);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int) {
    // An existing external status-line command must not accidentally launch or replace the desktop shell.
    // Retired hook: no stdin, output, credentials, settings, files, network or account calls.
    if (commandLine) {
        std::wstring_view args(commandLine);
        const auto first = args.find_first_not_of(L" \t");
        if (first != args.npos) {
            args.remove_prefix(first);
            if (args.substr(0, args.find_first_of(L" \t")) == L"--claude-statusline") return 0;
        }
    }
    struct LiveShutdown {
        ~LiveShutdown() {
            clipboard_history::Stop();
            custom::StopLive();
            custom::StopInputIndicator();
            custom::StopPower();
        }
    } liveShutdown;
    std::wstring arguments = commandLine ? commandLine : L"";
    // a start made by the shell for an elevated one (identity) takes the words that one was given.
    if (arguments.find_first_not_of(L" \t") == std::wstring::npos && identity::Current()) arguments = identity::HandedArguments();
    custom::InstallCrashLog();
    // --guard <process>: waits for the replacing app and gives the taskbar back if it ended without doing so;
    // --restore does that now.
    if (size_t at = arguments.find(L"--guard "); at != std::wstring::npos) {
        int code = takeover::Guard(DWORD(wcstoul(arguments.c_str() + at + 8, nullptr, 10)));
        notification_center::Recover();
        OsdGate::Recover();
        ToastGate::Recover();
        MediaFlight::Recover();
        return code;
    }
    // --center-test: looks up the test notification "OneTaskBar 확인" in the Windows centre without pressing it.
    if (arguments.find(L"--center-test") != std::wstring::npos) {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool reached = notification_center::Open({L"Windows PowerShell", L"OneTaskBar 확인", L"알림 열기 검사"}, false);
        if (SUCCEEDED(ready)) CoUninitialize();
        return reached ? 0 : 1;
    }
    if (arguments.find(L"--restore") != std::wstring::npos) {
        takeover::Restore();
        notification_center::Recover();
        ToastGate::Recover();
        OsdGate::Recover();
        MediaFlight::Recover();
        return 0;
    }
    // --after <process>: started by the settings to take its place (the taskbar replacement switched).
    if (size_t at = arguments.find(L"--after "); at != std::wstring::npos) {
        if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, DWORD(wcstoul(arguments.c_str() + at + 8, nullptr, 10)))) {
            WaitForSingleObject(old, 20000);
            CloseHandle(old);
        }
        arguments.erase(at, arguments.find_first_not_of(L"0123456789", at + 8) == std::wstring::npos
                                ? std::wstring::npos
                                : arguments.find_first_not_of(L"0123456789", at + 8) - at);
    }
    // The administrator support's processes and the plain copy that writes the desktop's right-click entry. All of them
    // stay outside the package and do one thing.
    if (arguments.find(L"--admin-helper") != std::wstring::npos) return admin::RunHelper();
    if (arguments.find(L"--admin-register") != std::wstring::npos) return admin::RunRegister(arguments);
    if (arguments.find(L"--admin-elevate") != std::wstring::npos) {
        admin::RunElevate(arguments);
        return 0;
    }
    if (arguments.find(L"--desktop-menu ") != std::wstring::npos) {
        bool done = menu_entry::Apply(outside::Word(arguments, L"--desktop-menu") == L"on");
        outside::Finish(arguments, done ? outside::Result::kDone : outside::Result::kFailed);
        return done ? 0 : 1;
    }
    // Maintenance, outside the package for the same reason (shell/Maintenance).
    if (arguments.find(L"--link-notifications") != std::wstring::npos) {
        outside::Result result = maintenance::RunLinkNotifications();
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    if (arguments.find(L"--install-update ") != std::wstring::npos) {
        outside::Result result = maintenance::RunInstallUpdate(arguments);
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    if (arguments.find(L"--remove-classic") != std::wstring::npos) {
        outside::Result result = maintenance::RunRemoveClassic();
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    // --open-panel widgets: the desktop's right-click entry asks the running app for the widget menu.
    if (arguments.find(L"--open-panel widgets") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(control, AppControl::kWidgetsMessage, 0, 0);
        }
        return 0;
    }
    // The installed copy takes the app's identity first (Windows notifications need it).
    // --settings: the running app opens its settings window (a first start opens it itself).
    if (arguments.find(L"--settings") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(control, AppControl::kSettingsMessage, 0, 0);
            return 0;
        }
    }
    if (arguments.find(L"--stop") == std::wstring::npos && identity::Relaunch(arguments)) return 0;
    if (arguments.find(L"--stop") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            PostMessageW(control, WM_CLOSE, 0, 0);
            return 0;
        }
        HWND running = FindWindowW(L"OneTaskBar.Native.Surface", kIslandTitle);
        if (running) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    // The chosen UI version and Animations switch (read again before every panel opens).
    style::Reload();
    if (arguments.find(L"--activation-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = activation::Check();
        activation::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--wallpaper-test") != std::wstring::npos)
        return wallpaper::CheckApis() ? 0 : 1;
    if (arguments.find(L"--rows-test") != std::wstring::npos)
        return settings::CheckRows() ? 0 : 1;
    if (arguments.find(L"--services-test") != std::wstring::npos)
        return settings::CheckServices() ? 0 : 1;
    if (arguments.find(L"--start-phone-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = StartMenu::CheckPhoneSetting();
        ClearPhone();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--pinned-tray-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = PinnedTraySource::Check();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--power-cadence-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool audio = AudioWatcher::CheckCache();
        const bool title = Marquee::CheckCache();
        const bool pressure = CheckFramePressure();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return audio && title && pressure ? 0 : 1;
    }
    if (arguments.find(L"--nowbar-reference-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = NowBar::CheckReference();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--dock-alignment-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = DockDisplays::CheckAlignment();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--clock-controls-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool commands = clock_controls::Check();
        const bool views = ActivityChips::CheckClock();
        activity::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return commands && views ? 0 : 1;
    }
    if (arguments.find(L"--clock-inspect-test") != std::wstring::npos) {
        const HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool inspected = clock_controls::InspectReal();
        if (SUCCEEDED(ready)) CoUninitialize();
        return inspected ? 0 : 1;
    }
    if (arguments.find(L"--prism-test") != std::wstring::npos) {
        return custom::PrismOverrideSelfTest() ? 0 : 1;
    }
    if (arguments.find(L"--live-notifications-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = activity::CheckNotifications();
        activity::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--island-reference-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = Island::CheckReference();
        activity::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--activity-output-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = DetailPanel::CheckActivityOutput();
        activity::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--dock-row-motion-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = Dock::CheckRowMotion();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--work-area-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = DockDisplays::CheckWorkArea();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--display-parts-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = DockDisplays::CheckParts();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments == L"--ai-select-test") {
        if(!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
        std::string report;
        const bool ok=ai_select::Check(report);
        std::ofstream(std::filesystem::path(DataFolder())/L"ai-select-check.txt")<<report;
        return ok?0:1;
    }
    if (arguments.find(L"--linked-apps-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = QuickPanel::CheckConnections();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--loading-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = LauncherPanel::CheckLoading();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--recent-apps-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = recent::Check();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--widget-displays-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        bool passed = false;
        {
            DesktopWidgets checked;
            passed = checked.CheckDisplays();
        }
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--dex-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = Dock::CheckDex();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--render-quality-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = Surface::CheckQuality();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--media-art-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = MediaCard::CheckArtwork();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--media-logo-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = MediaLogo::Check();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--topbar-output-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = TopBar::CheckOutput();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--source-satellites-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
        std::string report;const bool ok=TopBar::CheckSourceSatellites(report);
        std::ofstream(std::filesystem::path(DataFolder())/L"source-satellites.txt")<<report;
        Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
    }
    if (arguments.find(L"--companion-toast-route-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0)) return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
        std::string report;const bool ok=NoticeBanners::CheckHomeRoute(report);
        std::ofstream(std::filesystem::path(DataFolder())/L"companion-toast-route.txt")<<report;
        Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
    }
    if(arguments.find(L"--fixed-capsules-test")!=std::wstring::npos){
        if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
        std::string report;bool ok=TopBar::CheckFixedControls(report);
        std::ofstream(std::filesystem::path(DataFolder())/L"fixed-capsules.txt")<<report;
        Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
    }
    if (arguments.find(L"--companion-test") != std::wstring::npos || arguments.find(L"--calendar-origin-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
        const bool calendarOnly=arguments.find(L"--calendar-origin-test") != std::wstring::npos;
        std::string report; bool ok=CalendarPanel::CheckTopOrigin(report);
        if(!calendarOnly){
            ok=TopBar::CheckCompanion(report)&&ok;
            ok=NoticeBanners::CheckHomeRoute(report)&&ok;
            ok=FullscreenMedia::CheckActivityHub(report)&&ok;
        }
        std::ofstream(std::filesystem::path(DataFolder())/(calendarOnly?L"calendar-origin-check.txt":L"companion-check.txt"))<<report;
        Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
    }
    if (arguments.find(L"--topbar-art-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = TopBar::CheckArtwork();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--dock-power-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = Dock::CheckPower();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--topbar-power-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = TopBar::CheckPower();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--live-cards-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = TopBar::CheckLiveCards();
        activity::Shutdown();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--icons-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = iconshape::Check();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--touch-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = input::CheckTouch();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--options-test") != std::wstring::npos || arguments.find(L"--preferences-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = arguments.find(L"--preferences-test") != std::wstring::npos ? SettingsWindow::CheckWindow() : settings::ProbeWindow();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--notice-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = RunNoticeTest();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--data-test") != std::wstring::npos) {
        // Pins, unpins, hides and shows a made-up app in a copy of the data (ONETASKBAR_DATA_FOLDER only), logging each
        // result; the C# files of the PC are never touched by this.
        if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) == 0) return 2;
        data::AppRef app{L"C:\\NativeTest\\native-test.exe", L"네이티브 시험", L"", L"", L"C:\\NativeTest\\native-test.exe"};
        auto docked = [&] {
            for (const auto& pin : LoadDockPins())
                if (pin.key == app.key) return true;
            return false;
        };
        bool steps[] = {data::SetDockPinned(app, true), docked(), data::SetDockPinned(app, false), !docked(), data::SetStartPinned(app, true), data::StartPinned(app),
                        data::SetStartPinned(app, false), !data::StartPinned(app), data::SetHiddenApp(app.key, true), data::HiddenApp(app.key),
                        data::SetHiddenApp(app.key, false), !data::HiddenApp(app.key)};
        std::string report;
        for (bool step : steps) report += step ? "1" : "0";
        // Folders of the Start pins: new, rename, add, take out, dissolve, two apps into one.
        data::AppRef other{L"C:\\NativeTest\\native-test-2.exe", L"Native test 2", L"", L"", L"C:\\NativeTest\\native-test-2.exe"};
        const std::wstring file = L"start-pins.json";
        // "key(children)" of every tile, for comparing the layout.
        auto layout = [&] {
            std::wstring text;
            for (const auto& tile : LoadStartTiles()) {
                text += tile.key + L"[" + tile.name + L"]";
                for (const auto& child : tile.children) text += L"(" + child.key + L")";
                text += L";";
            }
            return text;
        };
        auto folderOf = [&](const std::wstring& key) {
            for (const auto& tile : LoadStartTiles())
                for (const auto& child : tile.children)
                    if (child.key == key) return tile;
            return StartTile{};
        };
        std::wstring before = layout();
        report += " folders ";
        auto step = [&](bool ok) { report += ok ? "1" : "0"; };
        step(data::SetStartPinned(app, true));
        step(data::SetStartPinned(other, true));
        std::wstring folder = data::CreateFolder(file, app.key);
        step(!folder.empty() && folderOf(app.key).key == folder);
        step(data::RenameFolder(file, folder, L"  Test folder\t ") && folderOf(app.key).name == L"Test folder");
        step(data::CombineInFolder(file, other.key, folder) && folderOf(other.key).key == folder && folderOf(other.key).children.size() == 2);
        step(data::ExtractFromFolder(file, other.key) && folderOf(other.key).key.empty() && folderOf(app.key).key == folder);
        step(data::DissolveFolder(file, folder) && folderOf(app.key).key.empty());
        step(data::CombineInFolder(file, other.key, app.key) && !folderOf(app.key).key.empty() && folderOf(app.key).key == folderOf(other.key).key);
        step(data::ExtractFromFolder(file, other.key) && data::ExtractFromFolder(file, app.key) && folderOf(app.key).key.empty());
        auto rank = [&](const std::wstring& key) {
            int at = 0;
            for (const auto& tile : LoadStartTiles()) {
                if (tile.key == key) return at;
                ++at;
            }
            return -1;
        };
        step(data::MoveTile(file, L"", app.key, other.key, true) == (rank(app.key) >= 0) && rank(app.key) == rank(other.key) + 1);
        step(data::MoveTile(file, L"", app.key, other.key, false) && rank(app.key) + 1 == rank(other.key));
        step(!data::MoveTile(file, L"", app.key, other.key, false));
        std::wstring pair = data::CombineInFolder(file, other.key, app.key) ? folderOf(app.key).key : L"";
        step(data::MoveTile(file, pair, app.key, other.key, true) && folderOf(app.key).children.back().key == app.key);
        step(data::ExtractFromFolder(file, other.key) && data::ExtractFromFolder(file, app.key) && folderOf(app.key).key.empty());
        step(data::SetStartPinned(app, false));
        step(data::SetStartPinned(other, false));
        step(layout() == before);
        // The dock order: the last of three apps moved before the first, apps not shown keeping their places.
        report += " order ";
        const std::wstring a = L"native-order-a", b = L"native-order-b", c = L"native-order-c";
        step(data::SetDockOrder({a, b, c}, {c, a, b}));
        ReloadDockOrder();
        step(DockRank(c) < DockRank(a) && DockRank(a) < DockRank(b));
        step(data::SetDockOrder({a, c}, {a, c}) == false);
        step(data::SetDockOrder({c, b}, {b, c}));
        ReloadDockOrder();
        step(DockRank(b) < DockRank(a) && DockRank(a) < DockRank(c));
        // Quick settings: a widget moved, resized, hidden and shown, a toggle out of the group and back, a switch.
        report += " quick ";
        toggles::Reload();
        {
            QuickLayout board;
            board.Load();
            auto place = [](const QuickLayout& layout) {
                std::wstring text;
                for (const auto& slot : layout.Items())
                    text += slot.key + L":" + std::to_wstring(slot.x) + L"," + std::to_wstring(slot.y) + L"," + std::to_wstring(slot.columns) + L"," +
                            std::to_wstring(slot.rows) + (slot.hidden ? L"h;" : L";");
                return text;
            };
            auto again = [] {
                QuickLayout layout;
                layout.Load();
                return layout;
            };
            step(board.Save() && place(again()) == place(board));
            step(board.Resize(L"wifi", 4, 1, false) && board.Find(L"wifi")->columns == 4 && board.Find(L"bluetooth")->y > 0);
            step(board.Move(L"bluetooth", 0, 0) && board.Find(L"bluetooth")->y == 0 && board.Find(L"wifi")->y > 0);
            board.SetHidden(L"bluetooth", true);
            board.SetHidden(L"bluetooth", false);
            step(board.Save() && place(again()) == place(board));
            board.Reset();
            step(board.Save() && again().Find(L"wifi")->columns == 2);
            QuickOrder order;
            order.Load();
            auto members = order.Members();
            step(members.size() > 2 && order.Extract(members[0]) && !order.Contains(members[0]));
            step(order.Regroup(members[0]) && order.Members().back() == members[0]);
            step(order.Move(members[0], members[1], false) && order.Members()[0] == members[0]);
            QuickOrder reread;
            reread.Load();
            step(reread.Members() == order.Members());
            bool hover = toggles::On(L"hover");
            step(toggles::Invoke(L"hover") == "Hover" && toggles::On(L"hover") != hover);
            toggles::Invoke(L"hover");
            toggles::Reload();
            step(toggles::On(L"hover") == hover);
        }
        Log("data-test", report);
        return report.find('0') == std::string::npos ? 0 : 1;
    }
    if (arguments.find(L"--start-data") != std::wstring::npos) {
        // What the Start menu would show, written to native-start-data.txt; nothing appears on screen.
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        std::wstring report;
        for (const auto& tile : LoadStartTiles()) {
            report += L"tile [" + tile.key + L"] appId=" + std::to_wstring(tile.appId.size()) + L" " + tile.name + L" | " + tile.IconSource() + (tile.Folder() ? L" | folder " + std::to_wstring(tile.children.size()) : L"") + L"\n";
        }
        for (const auto& item : ReadRecentItems(24)) report += L"recent " + item.path + L"\n";
        {
            // The themed icons too (offscreen), so the theme decisions land in the log.
            Com<ID2D1DeviceContext> offscreen;
            if (Graphics::Instance().D2D() && SUCCEEDED(Graphics::Instance().D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, offscreen.Put())))
                for (const auto& tile : LoadStartTiles())
                    if (!tile.Folder()) report += L"icon " + tile.IconSource() + (Icons::Get(offscreen.Get(), tile.IconSource(), 50) ? L" ok\n" : L" none\n");
            Icons::Clear();
        }
        {
            PhoneSnapshot phone = ReadPhone(true);
            report += L"phone available=" + std::to_wstring(phone.available) + L" name=" + phone.name + L" status=" + phone.status +
                      L" battery=" + phone.battery + L" connected=" + std::to_wstring(phone.connected) + L" bluetooth=" +
                      std::to_wstring(phone.bluetooth) + L" charging=" + std::to_wstring(phone.charging) + L" image=" +
                      std::to_wstring(phone.image ? 1 : 0) + L"\n";
            for (const auto& [route, uri] : phone.actions) report += L"phone action " + route + L" -> " + uri + L"\n";
        }
        ClearPhone();
        std::string utf8 = Narrow(report);
        HANDLE file = CreateFileW((DataFolder() + L"\\native-start-data.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, utf8.data(), DWORD(utf8.size()), &written, nullptr);
            CloseHandle(file);
        }
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --buds-test: shows the Galaxy Buds popup with a sample for a moment and saves a screenshot of it.
    if (arguments.find(L"--buds-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = BudsPopup::Check();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --dock-edges-test: preview docks on each edge, on an isolated data copy (no input or appbar).
    if (arguments.find(L"--dock-edges-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = RunDockEdgesTest();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --fullscreen-test: the fullscreen media surface with a sample track (no input).
    if (arguments.find(L"--thread-lifetime-test") != std::wstring::npos) {
        return CheckThreadLifetime() ? 0 : 1;
    }
    if (arguments.find(L"--reference-motion-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = LauncherPanel::CheckReferenceMotion();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--reference-ui-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = RunReferenceTest();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --flight-test: a window of our own folds into the media capsule and opens out again (no input).
    if (arguments.find(L"--fullscreen-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = RunFullscreenTest();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --flight-test: a window of our own folds into the media capsule and opens out again (no input).
    if (arguments.find(L"--flight-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = RunFlightTest();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--output-devices-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = CheckOutputDevices();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --nowbar-ink-test: the folded Now Bar alone (no input).
    if (arguments.find(L"--nowbar-order-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        bool passed = NowBar::CheckOrder();
        Icons::Clear();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    if (arguments.find(L"--nowbar-ink-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunNowBarInkTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --hud-test: times the volume bar (no input).
    if (arguments.find(L"--hud-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunHudTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --loc-test: native-loc-test.txt in the data folder (no window).
    if (arguments.find(L"--loc-test") != std::wstring::npos) {
        bool passed = false;
        const std::wstring text = loc::Samples(&passed);
        std::string utf8(size_t(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), utf8.data(), int(utf8.size()), nullptr, nullptr);
        std::ofstream((std::filesystem::path(DataFolder()) / L"native-loc-test.txt"), std::ios::binary) << utf8;
        return passed ? 0 : 1;
    }
    // --launch-test: the arrival of an app opened from the dock, onto a window of its own (nothing is launched).
    if (arguments.find(L"--launch-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunLaunchTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --activity-test: the live activities' clock and layout, on a test data folder only (it closes what runs).
    if (arguments.find(L"--activity-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return 2;
        std::string report;
        bool passed = activity::SelfTest(report);
        report += "\n";
        passed = ActivityChips::SelfTest(report) && passed;
        activity::Shutdown();
        std::ofstream((std::filesystem::path(DataFolder()) / L"native-activity-test.txt"), std::ios::binary) << report;
        return passed ? 0 : 1;
    }
    // --bar-widgets-test: the bar widget pills and their cards in a lane of their own (pictures, no input).
    if (arguments.find(L"--bar-widgets-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        std::string report;
        const bool passed = arguments.find(L"--placement-only") != std::wstring::npos ? BarWidgets::CheckPlacement(report) : BarWidgets::Check(report);
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        std::ofstream((std::filesystem::path(DataFolder()) / L"native-bar-widgets-test.txt"), std::ios::binary) << report;
        return passed ? 0 : 1;
    }
    // --oriel-test: sign-in codes found in notification words (no data written).
    if (arguments.find(L"--oriel-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return 2;
        std::string report;
        bool passed = activity::oriel::SelfTest(report);
        // Oriel's search answers: sums, timers and focus sessions.
        passed = search::CheckCommands(report) && passed;
        {
            RoInitialize(RO_INIT_SINGLETHREADED);
            Graphics::Instance().Create();
            wc::Compositor::Instance().Create();
            passed = SearchPanel::CheckCompanionPalette(report, DataFolder()) && passed;
            passed = WindowSwitcher::CheckMotion(report, DataFolder()) && passed;
            Icons::Clear();
            wc::Compositor::Instance().Release();
            Graphics::Instance().Release();
            RoUninitialize();
        }
        std::ofstream((std::filesystem::path(DataFolder()) / L"native-oriel-test.txt"), std::ios::binary) << report;
        return passed ? 0 : 1;
    }
    // --chips-test: the live activity chips beside a preview dock (no input).
    if (arguments.find(L"--chips-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunChipsTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    if (arguments.find(L"--island-order-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        const bool passed = Island::CheckOrder();
        Icons::Clear();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
        RoUninitialize();
        return passed ? 0 : 1;
    }
    // --island-test: the island with a sample track (no input).
    if (arguments.find(L"--island-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunIslandTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --band-test: the fullscreen safe area over a window of its own (no input).
    if (arguments.find(L"--band-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunBandTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --drop-test: the window drop previews and a window of its own placed on the left half (no input).
    if (arguments.find(L"--drop-test") != std::wstring::npos) {
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        RunDropTest();
        Graphics::Instance().Release();
        RoUninitialize();
        return 0;
    }
    // --widgets-test: the desktop widgets on a copy of the data (WidgetChecks.cpp); pictures into the report folder.
    if (arguments.find(L"--widgets-test") != std::wstring::npos) {
        wchar_t folder[MAX_PATH] = L"";
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", folder, MAX_PATH)) return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        std::string report;
        {
            DesktopWidgets checked;
            report = checked.Check(folder, [](const std::wstring& path) { SaveProbeScreen(path); });
        }
        Log("widgets-test", "result " + report);
        Graphics::Instance().Release();
        RoUninitialize();
        return !report.empty() && report.find('0') == std::string::npos ? 0 : 1;
    }
    // --apps-test: reads the installed apps and applies them to a copy of the data (ONETASKBAR_DATA_FOLDER), with both
    // folder options on and then off again; the counts go to the log.
    if (arguments.find(L"--apps-test") != std::wstring::npos) {
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return 2;
        RoInitialize(RO_INIT_SINGLETHREADED);
        auto found = catalog::Read();
        std::set<std::wstring> listed, now;
        Json before = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
        for (const auto& row : before.Items()) listed.insert(row["AppID"].String());
        std::vector<data::AppRef> installed;
        std::vector<std::pair<std::wstring, std::wstring>> rows;
        std::map<std::wstring, std::wstring> kinds, folders;
        int added = 0, gone = 0, kinded = 0, foldered = 0;
        for (const auto& app : found) {
            now.insert(app.appId);
            if (!listed.count(app.appId)) ++added;
            installed.push_back({app.appId, app.name, app.appId, L"", L""});
            rows.emplace_back(app.name, app.appId);
            kinds[app.appId] = catalog::Kind(app.name, app.appId);
            folders[app.appId] = app.folder;
            kinded += !kinds[app.appId].empty();
            foldered += !app.folder.empty();
        }
        for (const auto& id : listed) gone += !now.count(id);
        Log("apps-test", std::to_string(found.size()) + " read, " + std::to_string(listed.size()) + " in apps.json, " + std::to_string(added) + " new, " +
                             std::to_string(gone) + " gone, " + std::to_string(kinded) + " with a kind, " + std::to_string(foldered) + " in a Start folder");
        auto step = [](const char* name, bool wrote) { Log("apps-test", std::string(name) + (wrote ? ": written" : ": unchanged")); };
        step("catalog", data::SaveCatalog(rows));
        step("reconcile", data::ReconcileAppScreen(installed));
        step("reconcile again", data::ReconcileAppScreen(installed));
        auto windows = [&](const std::wstring& key) { return folders[key]; };
        auto kind = [&](const std::wstring& key) { return kinds[key]; };
        step("windows on", data::ApplyGroups(L"folder:windows:", windows, true, 1));
        step("auto on", data::ApplyGroups(L"folder:auto:", kind, true, 3));
        step("auto on again", data::ApplyGroups(L"folder:auto:", kind, true, 3));
        CopyFileW((LegacyDataFolder() + L"\\apps-layout.json").c_str(), (LegacyDataFolder() + L"\\apps-layout.grouped.json").c_str(), FALSE);
        step("auto off", data::ApplyGroups(L"folder:auto:", kind, false, 3));
        step("windows off", data::ApplyGroups(L"folder:windows:", windows, false, 1));
        return 0;
    }
    // --update-check: asks GitHub for the newest release, stable and beta, and logs the lines the window would show.
    if (arguments.find(L"--update-check") != std::wstring::npos) {
        for (bool betas : {false, true}) {
            std::wstring line = update::Check(betas);
            int length = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), nullptr, 0, nullptr, nullptr);
            std::string utf8(size_t(length), '\0');
            WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), utf8.data(), length, nullptr, nullptr);
            Log("update", utf8);
        }
        return 0;
    }
    // --download-test: the update download's checks, on a test data folder only.
    if (arguments.find(L"--download-test") != std::wstring::npos) {
        wchar_t folder[MAX_PATH] = {};
        if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", folder, MAX_PATH)) return 2;
        return update::DownloadSelfTest(folder) ? 0 : 1;
    }
    // --startup-check: asks Task Scheduler to check the sign-in task's definition; nothing is registered.
    if (arguments.find(L"--startup-check") != std::wstring::npos) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        return logon::Validate(true) ? 0 : 1;
    }
    bool probe = arguments.find(L"--probe") != std::wstring::npos;
    bool glassDemo = arguments.find(L"--glass-demo") != std::wstring::npos;
    HANDLE single = CreateMutexW(nullptr, TRUE, kInstance);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        Log("app", "already running");
        return 0;
    }
    // A single-threaded Windows Runtime apartment: COM, WinRT activation and the composition dispatcher queue.
    RoInitialize(RO_INIT_SINGLETHREADED);
    int code = 0;
    try {
        Graphics::Instance().Create();
        wc::Compositor::Instance().Create();
        // --replace: this app is the taskbar (not beside the running C# app, which already is).
        bool replace = arguments.find(L"--replace") != std::wstring::npos && !data::CSharpRunning() && !probe && !glassDemo;
        // The island only when the setting asks for it (the probe tests it either way).
        std::unique_ptr<Island> island;
        Island::holdsBand = replace;
        if (probe || (!style::companionBar && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DynamicIsland"].Bool(false))) island = std::make_unique<Island>();
        // Started by the sign-in task, this can come before Explorer's taskbar exists: how the taskbar was is only
        // read, and the screen edge only taken, once it is there.
        for (int waited = 0; replace && !FindWindowW(L"Shell_TrayWnd", nullptr) && waited < 60000; waited += 200) Sleep(200);
        // The taskbar may only now exist.
        if (island) island->Refresh();
        std::unique_ptr<AppControl> control;
        if (!probe && !glassDemo) control = std::make_unique<AppControl>(replace);
        // As the taskbar the popups are this app's (Windows' own are masked) unless the setting keeps Windows'.
        // Own popups off (NotificationPopups) or Windows' kept (NativeNotifications): Windows' toasts stay.
        auto mutePopups = [replace] {
            Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
            NoticeBanners::muted = (replace && settings["NativeNotifications"].Bool(false)) || !settings["NotificationPopups"].Bool(true);
        };
        mutePopups();
        // NativeStartKey / NativeSearch: which of the Windows key and Win+S stay Windows'.
        auto startKeys = [] {
            Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
            StartKey::SetStartKeys(!settings["NativeStartKey"].Bool(true), !settings["NativeSearch"].Bool(false));
        };
        startKeys();
        // The "Windows" choices of the panel buttons.
        auto windowsOwn = [](const char* key) { return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")[key].Bool(false); };
        Log("app", "started");
        if (probe) {
            RunProbe(*island);
        } else if (glassDemo) {
            // A glass panel held on screen for five seconds, to look at the blur by eye or in a screenshot.
            HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(monitor, &info);
            Surface glass(L"One TaskBar · glass demo", true, true);
            float scale = glass.Scale();
            int width = int(380 * scale), height = int(240 * scale);
            glass.Place((info.rcWork.left + info.rcWork.right - width) / 2, (info.rcWork.top + info.rcWork.bottom - height) / 2, width, height);
            auto box = D2D1::RectF(0, 0, 380, 240);
            glass.SetGlassShape(box, 34, true);
            glass.Draw([&](ID2D1DeviceContext* context) {
                Com<ID2D1SolidColorBrush> brush;
                context->CreateSolidColorBrush(D2D1::ColorF(0x1A1F29, .38f), brush.Put());
                auto shape = Squircle(box, 34);
                if (shape) context->FillGeometry(shape.Get(), brush.Get());
                brush->SetColor(D2D1::ColorF(0xFFFFFF, .22f));
                if (shape) context->DrawGeometry(shape.Get(), brush.Get(), 1.f);
                brush->SetColor(D2D1::ColorF(0xFFFFFF, 1));
                Text::Draw(context, L"네이티브 유리 · Direct2D + Composition", Text::Format(15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), box,
                           brush.Get());
            });
            glass.Show();
            DWORD until = GetTickCount() + 5000;
            MSG message;
            while (GetTickCount() < until) {
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
                Sleep(15);
            }
        } else {
            std::unique_ptr<Dock> dock;
            std::unique_ptr<StartMenu> start;
            std::unique_ptr<AppDrawer> drawer;
            std::unique_ptr<SearchPanel> search;
            std::unique_ptr<QuickPanel> quick;
            std::unique_ptr<DetailPanel> detail;
            std::unique_ptr<NoticePanel> notice;
            std::unique_ptr<NoticeBanners> banners;
            std::unique_ptr<BudsPopup> budsPopup;
            std::unique_ptr<CatalogRefresh> installed;
            std::unique_ptr<BudsWatcher> buds;
            std::unique_ptr<CalendarPanel> calendar;
            std::unique_ptr<ClipboardPanel> clipboardPanel;  // custom
            std::unique_ptr<StashPanel> stashPanel;  // Oriel's stash of dropped files
            std::unique_ptr<NowBar> nowBar;
            std::unique_ptr<ActivityChips> chips;
            std::unique_ptr<DesktopWidgets> widgets;
            std::unique_ptr<TopBar> top;
            std::unique_ptr<BarWidgets> dockWidgets, topWidgets, topWorldWidgets;
            std::unique_ptr<DockDisplays> displays;
            std::unique_ptr<MediaFlight> flight;
            NowBar* flightBar = nullptr;  // the capsule the flight under way goes to
            FullscreenBand band;
            FullscreenMedia screenMedia;
            std::shared_ptr<PinnedTraySource> pinnedTray;
            std::unique_ptr<TrayPanel> trayPanel;  // the hidden icons, while the Windows taskbar is taken over
            std::vector<NotificationFeed::Item> latest;  // the notifications the top bar shows
            std::unique_ptr<SettingsWindow> settings;
            std::unique_ptr<IconStudio> studio;
            std::unique_ptr<Hud> hud;
            std::unique_ptr<OsdGate> osd;
            std::unique_ptr<ToastGate> toasts;
            bool reading = false;  // Windows lets this app read notifications
            std::unique_ptr<WindowSwitcher> switcher;
            std::unique_ptr<Overview> overview;
            if (arguments.find(L"--no-dock") == std::wstring::npos) {
                dock.reset(new Dock(replace));
                if (replace) {
                    trayPanel.reset(new TrayPanel());
                    pinnedTray = std::make_shared<PinnedTraySource>();
                }
                start.reset(new StartMenu());
                Dock* owner = dock.get();
                StartMenu* menu = start.get();
                start->SetOwnedArea([owner](POINT point) { return owner->StartContains(point); });
                drawer.reset(new AppDrawer());
                AppDrawer* apps = drawer.get();
                drawer->SetOwnedArea([owner](POINT point) { return owner->StartContains(point); });
                search.reset(new SearchPanel());
                SearchPanel* finder = search.get();
                finder->sourceBounds = [owner] { return owner->SearchBounds(); };
                finder->companionBounds=[&top]{return top?top->CompanionSlotBounds():RECT{};};
                search->SetOwnedArea([owner](POINT point) { return owner->SearchContains(point) || owner->StartContains(point); });
                // The Fluid UI: each panel unfolds from its own part of the dock (DockHost.PlanFor).
                auto budOf = [owner](DockPart part) {
                    return [owner, part](const void* holder, Bud& bud) { return owner->PlanBud(part, holder, bud); };
                };
                start->SetBud(budOf(DockPart::Start));
                start->leftAnchor = [owner](RECT& box) { return owner->StartLeftRect(box); };
                drawer->leftAnchor = [owner](RECT& box) { return owner->StartLeftRect(box); };
                search->SetBud(budOf(DockPart::Search));
                search->leftAnchor = [owner](RECT& box) { return owner->SearchLeftRect(box); };
                // One launcher screen takes another's place (in the Fluid UI its sheet changes into the next one's).
                auto showApps = [menu, apps, finder] {
                    LauncherPanel* from = nullptr;
                    if (menu->Visible()) from = menu;
                    else if (finder->Visible()) from = finder;
                    if (from != menu) menu->HideNow();
                    if (from != finder) finder->HideNow();
                    if (from) apps->OpenReplacing(*from);
                    else apps->Open();
                };
                start->SetAllApps(showApps);
                // ToggleSearch: the other launcher panels go and the search opens, with the typed text if any.
                auto openSearch = [menu, apps, finder](const std::wstring& text) {
                    LauncherPanel* from = nullptr;
                    if (menu->Visible()) from = menu;
                    else if (apps->Visible()) from = apps;
                    if (from != menu) menu->HideNow();
                    if (from != apps) apps->HideNow();
                    finder->OpenWith(text, from);
                };
                start->SetSearch(openSearch);
                drawer->SetSearch(openSearch);
                search->SetAppScreen(showApps);
                // The installed apps are read again as the C# app does (new ones join the app screen).
                if (replace) {
                    installed.reset(new CatalogRefresh());
                    CatalogRefresh* list = installed.get();
                    installed->changed = [apps] { apps->AppsChanged(); };
                    drawer->opened = [list] { list->Refresh(); };
                    installed->Refresh();
                }
                start->Warm();
                drawer->Warm();
                // A while after start, one at a time and only while no panel shows: the big panels draw once hidden.
                {
                    static StartMenu* warmStart;
                    static AppDrawer* warmApps;
                    static SearchPanel* warmFinder;
                    static int warmStep;
                    warmStart = menu;
                    warmApps = apps;
                    warmFinder = finder;
                    warmStep = 0;
                    static UINT_PTR warmTimer = 0;
                    static TIMERPROC warmTick = [](HWND, UINT, UINT_PTR id, DWORD) {
                        if (warmStart->Visible() || warmApps->Visible() || warmFinder->Visible()) return;
                        if (warmStep == 0) warmApps->Preheat();
                        else if (warmStep == 1) warmStart->Preheat();
                        else if (warmStep == 2) warmFinder->Preheat();
                        if (++warmStep > 2) {
                            KillTimer(nullptr, id);
                            warmTimer = 0;
                        } else {
                            warmTimer = SetTimer(nullptr, id, 1500, warmTick);
                        }
                    };
                    warmTimer = SetTimer(nullptr, 0, 5000, warmTick);
                }
                // The start piece closes whichever launcher panel is open; the search button toggles the search.
                dock->SetStartAction([menu, apps, finder, windowsOwn] {
                    if (windowsOwn("NativeStartButton")) {
                        menu->HideNow();
                        apps->HideNow();
                        finder->HideNow();
                        StartKey::SystemStart();
                        return;
                    }
                    if (apps->Visible()) {
                        apps->Close();
                        return;
                    }
                    finder->HideNow();
                    menu->Toggle();
                });
                dock->appsAction = [apps, showApps] {
                    if (apps->Visible()) apps->Close();
                    else showApps();
                };
                // A dock pin changed from a Start or all-apps menu: the dock reads its pins again.
                dockPinsChanged = [owner] { owner->ReloadPins(); };
                dock->SetSearchAction([finder, openSearch, windowsOwn] {
                    if (windowsOwn("NativeSearch")) {
                        finder->HideNow();
                        StartKey::SystemChord('S');
                        return;
                    }
                    if (finder->Visible()) finder->Close();
                    else openSearch(L"");
                });
                // Quick settings from the status pill (TogglePanel): the launcher panels go at once.
                quick.reset(new QuickPanel());
                QuickPanel* panel = quick.get();
                quick->SetOwnedArea([owner](POINT point) { return owner->StatusContains(point); });
                // ShowDetail: a quick settings page takes the panel's place; its back key brings quick settings again.
                detail.reset(new DetailPanel());
                DetailPanel* page = detail.get();
                detail->SetOwnedArea([owner](POINT point) { return owner->StatusContains(point); });
                // In UI 9.5 quick settings and its pages are one panel: each takes the other's outline over (PanelMorph.Replace).
                quick->showDetail = [panel, page](const std::wstring& name) { page->OpenPage(name, panel); };
                quick->showAppVolumes = [panel, page] {
                    page->OpenPage(L"sound", panel);
                    page->ShowApps(true);
                };
                quick->SetBud(budOf(DockPart::Quick));
                // A page keeps the part quick settings (or the notification centre) had taken.
                detail->SetBud([owner](const void* holder, Bud& bud) { return owner->PlanBud(owner->Taken(), holder, bud); });
                detail->back = [panel, page] { panel->OpenReplacing(*page); };
                // The notification centre from the dock clock (ToggleNotifications); its count is the clock's badge.
                notice.reset(new NoticePanel());
                NoticePanel* centre = notice.get();
                notice->SetBud(budOf(DockPart::Clock));
                notice->SetOwnedArea([owner](POINT point) { return owner->StatusContains(point); });
                notice->countChanged = [owner](int count) { owner->SetNoticeCount(count); };
                notice->openQuick = [panel, centre] { panel->OpenReplacing(*centre); };
                quick->openNotices = [panel, centre] { centre->OpenReplacing(*panel); };
                notice->openSound = [page, centre] {
                    centre->HideNow();
                    page->OpenPage(L"sound");
                };
                // New notifications pop up at the bottom right (NotificationBanners); a click opens the notification.
                banners.reset(new NoticeBanners());
                NoticeBanners* popups = banners.get();
                popups->open = [](const NotificationFeed::Item& item) {
                    if (!item.appId.empty()) activation::Open(item);  // the app's own notices (the timer) open nothing
                };
                popups->inlineHome = [&top,&latest](const NotificationFeed::Item& item){
                    if(!top)return false;
                    top->openInlineNotice=[&latest](const std::wstring& appId,UINT32 id){
                        auto found=std::find_if(latest.begin(),latest.end(),[&](const auto& current){return current.id==id&&current.appId==appId;});
                        if(found!=latest.end()&&!found->appId.empty())activation::Open(*found);
                    };
                    return top->ShowInlineNotice(item);
                };
                popups->bar = [owner](RECT& box) { return owner->BarRect(box); };
                popups->island = [&island, popups](const NotificationFeed::Item& item) { return island && island->ShowNotice(item, popups->open); };
                // Galaxy Buds connecting, or Samsung's notice about them, shows in the Buds popup.
                budsPopup.reset(new BudsPopup());
                BudsPopup* card = budsPopup.get();
                card->openNotification = [](const NotificationFeed::Item& item) { activation::Open(item); };
                card->openBluetooth = [page] { page->OpenPage(L"bluetooth"); };
                card->island = [&island](const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open) {
                    return island && island->ShowNotice(item, std::move(open));
                };
                popups->buds = [card](const NotificationFeed::Item& item) { return card->Take(item); };
                if (replace) {
                    buds.reset(new BudsWatcher());
                    buds->connected = [card](const std::wstring& name, const std::wstring& detail) {
                        if (!activity::BudsConnected(name, detail)) card->Connected(name, detail);
                    };
                }
                notice->snapshot = [popups, &reading, &toasts, &top, &latest](const NotificationFeed::State& state) {
                    latest = state.items;
                    activity::ObserveNotifications(state);
                    if (top) top->SetNotices(latest);
                    bool allowed = state.access == NotificationFeed::Access::Allowed;
                    if (allowed != reading) {
                        reading = allowed;
                        if (toasts) toasts->Refresh();
                    }
                    popups->Observe(state);
                };
                if (replace) toasts.reset(new ToastGate([&reading] { return reading && !NoticeBanners::muted; }));
                // The clocks of the notification centre and quick settings open the calendar beside them.
                calendar.reset(new CalendarPanel());
                stashPanel.reset(new StashPanel());
                {
                    StashPanel* stashView = stashPanel.get();
                    activity::oriel::openStash = [stashView] { stashView->Toggle(); };
                }
                CalendarPanel* days = calendar.get();
                notice->openCalendar = [days](HWND beside) { days->ToggleBeside(beside); };
                quick->openCalendar = [days](HWND beside) { days->ToggleBeside(beside); };
                // The island pill's day: its notification and week tiles open these, and it sums up the notifications.
                Island::openNotices = [centre] { centre->FromTop(0); centre->Open(); };
                Island::openCalendar = [days] { days->ToggleTop(); };
                Island::recentNotices = [&latest] { return latest; };
                // the clipboard panel from the quick settings header.
                if (replace) {
                    clipboard_history::Start();
                    clipboardPanel.reset(new ClipboardPanel());
                    ClipboardPanel* clips = clipboardPanel.get();
                    quick->openClipboard = [clips](HWND beside) { clips->ToggleBeside(beside); };
                }
                notice->link = [] { LinkNotifications(nullptr); };
                notice->Start();
                // Restarted after the notification connection: ask for Windows' consent right away.
                if (identity::Current() && arguments.find(L"--notify-access") != std::wstring::npos) notice->RequestAccess();
                // The Now Bar left of the dock while something plays; its output key opens the sound page.
                Surface::raised = nullptr;
                nowBar.reset(new NowBar([owner] { return owner->StartX(); }, [owner] { return owner->Top(); }));
                nowBar->openSound = [page] { page->OpenPage(L"sound"); };
                nowBar->openOutput = [page](const Bud& source) { page->OpenOutput(source); };
                Island::openOutput = nowBar->openOutput;
                nowBar->spaceChanged = [owner](float length) { owner->SetMediaSpace(length); };
                // Custom MediaBesideTray.
                nowBar->insideLeft = [owner] { return owner->StatusLeft(); };
                nowBar->insideChanged = [owner](float width) { owner->SetMediaInside(width); };
                {
                    NowBar* bar = nowBar.get();
                    owner->statusMoved = [bar] { bar->Follow(); };
                    owner->mediaLeadPressed = [bar] { bar->Open(); };
                    nowBar->freeSpan = [owner](float& left, float& right) {
                        if (!owner->AppsLeft() || owner->AppsRight() < 0 || owner->StatusLeft() < 0) return false;
                        left = owner->AppsRight();
                        right = owner->StatusLeft();
                        return true;
                    };
                }
                Island::openSound = [page] { page->OpenPage(L"sound"); };
                nowBar->openFullscreen = [&screenMedia, bar = nowBar.get()] { screenMedia.Open(bar->Handle()); };
                // The other live activities (timer, stopwatch, screen recording) beside the media capsule.
                {
                    NowBar* media = nowBar.get();
                    chips.reset(new ActivityChips(
                        [media] {
                            NowBar::Line line = media->DockLine();
                            ActivityChips::Place at;
                            at.shown = line.shown;
                            at.media = line.media;
                            at.mediaRight = line.right;
                            at.mediaBottom = line.bottom;
                            at.top = line.top;
                            at.gap = line.gap;
                            at.origin = line.origin;
                            at.centre = line.centre;
                            at.middle = line.middle;
                            at.roomLeft = line.roomLeft;
                            at.roomRight = line.roomRight;
                            at.mediaWidth = line.mediaWidth;
                            return at;
                        },
                        [] { return style::DockMonitor(); }));
                    ActivityChips* beside = chips.get();
                    media->reserve = [beside](float gap, bool playing) { return beside->Reserved(gap, playing); };
                    media->spaceChanged = [owner, beside](float length) { owner->SetMediaSpace(length + beside->SideLength(length > 0)); };
                    media->placed = [beside] { beside->Refresh(); };
                    media->unfolding = [beside] { beside->Fold(); };
                    media->folded = [beside] { beside->Fold(); };
                    media->starting = [] { activity::OpenClock(); };
                    beside->changed = [media] { media->Reload(); };
                    // Now Bar items in one bar (NowBarStack).
                    beside->mediaPresent = [media] { return media->MediaWanted(); };
                    beside->raiseMedia = [media] { media->Raise(); };
                    // an open player or card is never covered by a dock piece that raises itself; a
                    // panel (reaching higher than the open Now Bar) may still come over it.
                    Surface::raised = [media, beside](HWND window) {
                        HWND player = media->Expanded() ? media->Handle() : nullptr, card = beside->Expanded() ? beside->Handle() : nullptr;
                        for (HWND open : {player, card}) {
                            if (!open || open == window || window == media->Handle() || window == beside->Handle()) continue;
                            RECT mine, theirs, both;
                            if (!GetWindowRect(open, &mine) || !GetWindowRect(window, &theirs) || !IntersectRect(&both, &mine, &theirs)) continue;
                            if (theirs.top < mine.top + 12) continue;
                            SetWindowPos(open, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                        }
                    };
                    media->moved = [beside] { beside->Follow(); };
                    // the chips lay out the whole row, the media capsule's place included.
                    media->slot = [beside] { return beside->MediaSlot(); };
                    media->round = [beside] { return beside->MediaRound(); };
                    media->canDrag = [beside] { return beside->CanDragMedia(); };
                    media->dragging = [beside](float offset) { beside->MediaDrag(offset); };
                    media->dragged = [beside] { beside->MediaDragEnd(); };
                    beside->mediaMoved = [media] { media->Replace(); };
                    beside->mediaOpen = [media] { return media->Opened(); };
                    media->yielded = [beside] { return beside->MediaYields(); };
                    media->switchTo = [beside](int direction, bool horizontal) { beside->Switch(direction, horizontal); };
                    media->stackDots = [beside] { return beside->Stacked() ? beside->Dots() : std::pair<int, int>{0, 0}; };
                    media->dotsAlpha = [beside] { return beside->DotsAlpha(); };
                    beside->expanding = [media] { media->Fold(); };
                    owner->laidOut = [media] {
                        media->Reload();
                        media->ReloadSoon();  // once more when the dock's own resizing has settled
                    };
                    media->Reload();
                }
                quick->openFullscreen = [&screenMedia] { screenMedia.Open(GetForegroundWindow()); };
                screenMedia.invokeAction = [panel](const std::wstring& key) { panel->InvokeAction(key); };
                screenMedia.openSearch = [openSearch] { openSearch(L""); };
                screenMedia.openSound = [page] { page->OpenPage(L"sound"); };
                // The desktop widgets in the desktop's icon view; the search widget opens the search.
                widgets.reset(new DesktopWidgets());
                widgets->openSearch = [openSearch] { openSearch(L""); };
                widgets->Start(arguments.find(L"--panel-probe") != std::wstring::npos);
                // Oriel's bar widgets: pills left of the dock's status capsule and right of the top bar's clock.
                dockWidgets = std::make_unique<BarWidgets>(false, [owner](RECT& lane) {
                    return owner->LowerWidgetLane(lane);
                });
                owner->lowerLaneChanged = [strip = dockWidgets.get()] { strip->LowerLaneChanged(); };
                owner->ReserveLowerWidgets(dockWidgets->MinimumLane());
                dockWidgets->openCalendar = [days, owner] { days->ToggleBeside(owner->StatusWindow()); };
                topWidgets = std::make_unique<BarWidgets>(true, [&top](RECT& lane) {
                    if (!top || !IsWindowVisible(top->LeftWindow())) return false;
                    if (style::companionBar) return top->CompanionWidgetLane(lane);
                    RECT left{};
                    GetWindowRect(top->LeftWindow(), &left);
                    MONITORINFO info{sizeof(info)};
                    GetMonitorInfoW(MonitorFromWindow(top->LeftWindow(), MONITOR_DEFAULTTONEAREST), &info);
                    const int dpi = GetDpiForWindow(top->LeftWindow());
                    // Up to the middle, clear of the island.
                    lane = RECT{left.right + MulDiv(8, dpi, 96), left.top, (info.rcMonitor.left + info.rcMonitor.right) / 2 - MulDiv(150, dpi, 96), left.bottom};
                    return lane.right - lane.left > 40;
                }, BarWidgets::Slot::Left);
                topWorldWidgets = std::make_unique<BarWidgets>(true, [&top](RECT& lane) {
                    return top && top->CompanionWorldLane(lane);
                }, BarWidgets::Slot::Right);
                topWidgets->PairWith(*topWorldWidgets);
                topWidgets->openCalendar = [days] { days->ToggleTop(); };
                topWorldWidgets->openCalendar = topWidgets->openCalendar;
                for (auto* bar : {dockWidgets.get(), topWidgets.get(), topWorldWidgets.get()}) {
                    bar->readMedia = [source = nowBar.get()]() -> const MediaSession::State& { return source->WidgetMedia(); };
                    bar->toggleMedia = [source = nowBar.get()] { source->WidgetPlayPause(); };
                }
                nowBar->widgetMediaChanged = [&dockWidgets, &topWidgets, &topWorldWidgets] {
                    if (dockWidgets) dockWidgets->MediaChanged();
                    if (topWidgets) topWidgets->MediaChanged();
                    if (topWorldWidgets) topWorldWidgets->MediaChanged();
                };
                // The top status bar (TopStatusBar): its parts open the same panels under it.
                auto makeTop = [menu, apps, finder, panel, page, centre, days, replace, owner, &clipboardPanel, &topWidgets, &topWorldWidgets, &pinnedTray, &trayPanel, &top, &latest, &screenMedia, showApps, windowsOwn] {
                    if (!style::companionBar && !style::dexStyle && !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["TopStatusBar"].Bool(false)) {
                        LauncherPanel::barArea = nullptr;
                        days->RetireClock();
                        top.reset();
                        owner->SetPinnedTray(pinnedTray, [tray = trayPanel.get(), source = pinnedTray](const RECT& anchor) {
                            if (tray)
                                tray->TogglePinned(anchor, style::DockAtTop(), source);
                        });
                        return;
                    }
                    const auto showPinnedBesideDock=[tray=trayPanel.get(),source=pinnedTray](const RECT& anchor){
                        if(tray)tray->TogglePinned(anchor,style::companionBar||style::DockAtTop(),source);
                    };
                    owner->SetPinnedTray(style::companionBar?pinnedTray:nullptr,showPinnedBesideDock);
                    if (top) {
                        top->SetPinnedTray(style::companionBar?nullptr:pinnedTray,[tray=trayPanel.get(),source=pinnedTray](const RECT& anchor){
                            if(tray)tray->TogglePinned(anchor,true,source);
                        });
                        top->Refresh();
                        return;
                    }
                    top = std::make_unique<TopBar>(replace);
                    top->openFullscreen = [&screenMedia] { screenMedia.Open(GetForegroundWindow()); };
                    top->openApps = showApps;
                    top->placeCompanionDockStatus=[owner](const RECT& lane){return owner->PlaceCompanionStatus(lane);};
                    owner->companionStatusFootprintChanged=[&top,statusBar=top.get()]{
                        if(top.get()==statusBar)statusBar->RefreshCompanionOffsets();
                    };
                    top->companionDockControl=[owner](bool notices){return owner->CompanionStatusControl(notices);};
                    top->companionDockStatusHit=[owner](POINT point){return owner->CompanionStatusHit(point);};
                    top->companionLaneGeometry=[strip=topWidgets.get(),world=topWorldWidgets.get()](const RECT& clock,const RECT& controls,const RECT& detail){
                        if(strip)strip->FollowCompanionLane(clock,detail);
                        if(world)world->FollowCompanionLane(controls,detail);
                    };
                    top->SetPinnedTray(style::companionBar?nullptr:pinnedTray, [tray = trayPanel.get(), source = pinnedTray](const RECT& anchor) {
                        if (tray)
                            tray->TogglePinned(anchor, true, source);
                    });
                    auto only = [menu, apps, finder, panel, page, centre](LauncherPanel* keep) {
                        for (LauncherPanel* other : {static_cast<LauncherPanel*>(menu), static_cast<LauncherPanel*>(apps), static_cast<LauncherPanel*>(finder),
                                                     static_cast<LauncherPanel*>(panel), static_cast<LauncherPanel*>(page), static_cast<LauncherPanel*>(centre)})
                            if (other != keep) other->HideNow();
                    };
                    top->openCalendar = [days, only] {
                        if (!days->Visible()) only(nullptr);
                        days->ToggleTop();
                    };
                    days->clockOwner = [&top] { return top.get(); };
                    top->retireCalendarFace = [days] { days->RetireClock(); };
                    top->openCalendarFromCapsule = [days,bar=top.get()](const RECT& capsule) {
                        days->openWithoutFocus=bar->CompanionOpeningFromHover();
                        days->ToggleFromTopCapsule(capsule);
                    };
                    TopBar* statusBar=top.get();
                    statusBar->calendarFootprintChanged=[statusBar](const RECT& source,const RECT& visible) {
                        statusBar->ReflowFromCalendar(source,visible);
                    };
                    top->retireUpperFinder=[finder]{finder->HideNow();};
                    const auto finderLifetime=statusBar->FixedLifetime();
                    finder->finderFootprint=[finderLifetime,statusBar](const RECT& drawn){
                        if(!finderLifetime.expired())statusBar->ReflowFromFinder(drawn);
                    };
                    finder->paintFinder=[finderLifetime,statusBar](auto*c,D2D1_RECT_F box,float a){
                        if(!finderLifetime.expired())statusBar->PaintFinderInk(c,box,a);
                    };
                    top->openUpperFinder=[finder,menu,apps,windowsOwn](const RECT& source){
                        menu->HideNow();apps->HideNow();
                        if(windowsOwn("NativeSearch")){finder->HideNow();StartKey::SystemChord('S');}
                        else finder->OpenFromUpperFinder(source);
                    };
                    using TopTarget=TopBar::CompanionPanel;
                    auto dismissTop=[statusBar,days,centre,panel,page,finder,clips=clipboardPanel.get()](TopTarget keep){
                        if(!style::companionBar)return;
                        statusBar->YieldCompanionPanels(keep);
                        if(keep!=TopTarget::Finder&&finder->Visible())finder->Close();
                        if(keep!=TopTarget::Calendar&&days->Visible())days->Close();
                        if(keep!=TopTarget::Notifications&&centre->Visible())centre->Close();
                        if(keep!=TopTarget::Quick&&panel->Visible())panel->Close();
                        if(keep!=TopTarget::Output&&keep!=TopTarget::Detail&&page->Visible())page->Close();
                        if(keep!=TopTarget::Clipboard&&clips&&clips->Visible())clips->Close();
                    };
                    BarWidgets* strip=topWidgets.get();
                    BarWidgets* world=topWorldWidgets.get();
                    top->beforeCompanionOpen=[dismissTop,strip,world](TopTarget keep){
                        dismissTop(keep);
                        if(keep==TopTarget::Widget)return;
                        if(strip)strip->CloseForPeer();
                        if(world)world->CloseForPeer();
                    };
                    auto beforeWidget=[&top,dismissTop](BarWidgets* peer) {
                        if(!top || !style::companionBar)return;
                        dismissTop(TopTarget::Widget);
                        if(peer)peer->CloseForPeer();
                    };
                    if(strip)strip->beforeStudioOpen=[beforeWidget,world] {beforeWidget(world);};
                    if(world)world->beforeStudioOpen=[beforeWidget,strip] {beforeWidget(strip);};
                    if (strip) strip->studioFootprintChanged=[&top,statusBar](const RECT&,const RECT& visible) {
                        if(top.get()==statusBar)statusBar->ReflowFromStudio(false,visible);
                    };
                    if (world) world->studioFootprintChanged=[&top,statusBar](const RECT&,const RECT& visible) {
                        if(top.get()==statusBar)statusBar->ReflowFromStudio(true,visible);
                    };
                    statusBar->companionExternalFootprint=[strip,world](const RECT& visible) {
                        if(strip)strip->ReflowFromTopPanel(visible);
                        if(world)world->ReflowFromTopPanel(visible);
                    };
                    top->companionPanelOpen=[days,centre,panel,page,clips=clipboardPanel.get()](TopTarget target){
                        switch(target) {
                        case TopTarget::Calendar:return days->Visible();
                        case TopTarget::Notifications:return centre->Visible();
                        case TopTarget::Quick:return panel->Visible();
                        case TopTarget::Output:case TopTarget::Detail:return page->Visible();
                        case TopTarget::Clipboard:return clips&&clips->Visible();
                        default:return false;
                        }
                    };
                    if(clipboardPanel)top->openCompanionClipboard=[clips=clipboardPanel.get(),statusBar](const RECT& source){
                        clips->openWithoutFocus=statusBar->CompanionOpeningFromHover();
                        clips->ToggleFromTopCapsule(source,statusBar);
                    };
                    top->openCompanionOutput=[page,statusBar](const RECT& source){
                        if(IsRectEmpty(&source))return;
                        page->openWithoutFocus=statusBar->CompanionOpeningFromHover();
                        page->FromFixedCapsule(*statusBar,7,source,true);
                        page->OpenPage(L"sound");
                    };
                    const auto openTopNotices = [centre, panel, page, only, windowsOwn, menu, apps, finder,owner] {
                        if (status_route::UsesWindows(status_route::Action::Notifications,windowsOwn)) {
                            only(nullptr);
                            StartKey::SystemChord(status_route::Describe(status_route::Action::Notifications).systemKey);
                            return;
                        }
                        if (centre->Visible()) {
                            centre->Close();
                            return;
                        }
                        if(style::companionBar){
                            menu->HideNow();apps->HideNow();finder->HideNow();
                            panel->Close();page->Close();
                            centre->FromDockStatus(*owner);
                        }else{
                            only(centre);
                            centre->FromTop(2);
                        }
                        centre->Open();
                    };
                    top->dismissHomeNotices = [centre](const auto& ids) { centre->Dismiss(ids); };
                    top->clearHomeNotices = [centre] { centre->ClearNotices(); };
                    top->openNotices = [statusBar, centre, openTopNotices] {
                        centre->openWithoutFocus=statusBar->CompanionOpeningFromHover();
                        openTopNotices();
                    };
                    top->openQuick = [panel, page, centre, menu, apps, finder, only, windowsOwn, statusBar,owner] {
                        if (status_route::UsesWindows(status_route::Action::QuickSettings,windowsOwn)) {
                            only(nullptr);
                            StartKey::SystemChord(status_route::Describe(status_route::Action::QuickSettings).systemKey);
                            return;
                        }
                        if (panel->Visible() || page->Visible()) {
                            panel->Close();
                            page->Close();
                            return;
                        }
                        if(style::companionBar){
                            menu->HideNow();apps->HideNow();finder->HideNow();
                            centre->Close();
                            panel->openWithoutFocus=statusBar->CompanionOpeningFromHover();
                            panel->FromDockStatus(*owner);
                        }else{
                            only(panel);
                            panel->FromTop(2);
                        }
                        panel->Open();
                    };
                    page->homeSourceOwnership=[&top,statusBar](bool owned){if(top.get()==statusBar)statusBar->HoldCompactForDetail(owned);};
                    page->homeFootprintChanged=[&top,statusBar](const RECT& visible){
                        if(top.get()==statusBar)statusBar->ReflowFromHomeDetail(visible);
                    };
                    top->invokeHomeQuickAction=[panel](const std::wstring& key){panel->InvokeAction(key);};
                    top->homeQuickSnapshot=[panel](){return panel->SnapshotForHome();};
                    top->openHomeDetail = [&top,statusBar,page,only,windowsOwn](const std::wstring& key) {
                        const auto* uri=companion_home::SystemPage(key);
                        if(!uri)return;
                        if(status_route::UsesWindows(status_route::Action::QuickSettings,windowsOwn)){
                            only(nullptr);
                            shell::Open(uri);
                            return;
                        }
                        const RECT source=statusBar->ExpandedHomeBounds();
                        if(statusBar->beforeCompanionOpen)statusBar->beforeCompanionOpen(TopTarget::Detail);
                        page->OpenHomePage(key,source,[&top,statusBar] {
                            if(style::companionBar && top.get()==statusBar) top->ReturnToCompanionHome(true);
                        });
                    };
                    top->openSound = [page, only, statusBar] {
                        only(page);
                        if (style::companionBar) page->FromStatusCapsule(statusBar->CompanionSlotBounds());
                        else page->FromTop(2);
                        page->OpenPage(L"sound");
                    };
                    top->openOutput = [page, only](const Bud& source) {
                        only(page);
                        page->OpenOutput(source);
                    };
                    TopBar* bar = top.get();
                    if (trayPanel) {
                        TrayPanel* tray = trayPanel.get();
                        top->openTray = [tray, bar, only] {
                            if (Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeTrayOverflow"].Bool(false)) {
                                ToggleWindowsTray();
                                return;
                            }
                            only(nullptr);
                            tray->Toggle(bar->TrayChevron(), true);
                        };
                    }
                    LauncherPanel::barArea = [bar](POINT at) { return bar->Contains(at); };
                    top->SetNotices(latest);
                    top->fullscreenPresentation = [strip, world, owner, panel, page, centre, days, finder, clips=clipboardPanel.get()](float opacity, bool interactive, bool parked) {
                        if (strip) strip->SetUpperFullscreenPresentation(opacity, interactive, parked);
                        if (world) world->SetUpperFullscreenPresentation(opacity, interactive, parked);
                        owner->SetCompanionStatusScene(opacity, interactive);
                        for (LauncherPanel* upper : {static_cast<LauncherPanel*>(panel), static_cast<LauncherPanel*>(page),
                                                     static_cast<LauncherPanel*>(centre), static_cast<LauncherPanel*>(days),
                                                     static_cast<LauncherPanel*>(clips), static_cast<LauncherPanel*>(finder)})
                            if (upper) upper->SetUpperFullscreenScene(opacity, interactive, parked);
                    };
                    top->WatchFullscreenScene();
                };
                makeTop();
                Island::safeAreaChanged = [&top](bool black) {
                    if (top) {
                        top->OnBlack(black);
                        top->Raise();
                    }
                };
                if (island) island->RefreshSafeArea();
                if (control) control->desktopChanged = [&widgets, &top, &displays, &island] {
                    if (island) island->Refresh();
                    if (displays) displays->Rebuild();
                    if (widgets) widgets->Rebuild();
                    if (top) top->Refresh();
                };
                if (replace && control) {
                    // The Windows key and Win+S open this app's Start and search.
                    control->startKey = [menu, apps, finder, openSearch, owner](bool searching) {
                        owner->Reveal();
                        if (searching) {
                            openSearch(L"");
                        } else if (apps->Visible()) {
                            apps->Close();
                        } else {
                            finder->HideNow();
                            menu->Toggle();
                        }
                    };
                    AppControl* keeper = control.get();
                    NowBar* bar = nowBar.get();
                    if (trayPanel) {
                        TrayPanel* tray = trayPanel.get();
                        // An overflow that cannot be read leaves the old way: the Windows taskbar for a while.
                        tray->failed = [keeper] { keeper->ShowTray(); };
                        dock->SetTrayAction([tray, owner, menu, apps, finder, panel, page, centre] {
                            if (Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeTrayOverflow"].Bool(false)) {
                                ToggleWindowsTray();
                                return;
                            }
                            owner->ClosePreviews();
                            menu->HideNow();
                            apps->HideNow();
                            finder->HideNow();
                            panel->HideNow();
                            page->HideNow();
                            centre->HideNow();
                            tray->Toggle(owner->TrayChevron(), style::companionBar||style::DockAtTop());
                        });
                    }
                    control->trayShown = [owner, bar, &top, &dockWidgets, &topWidgets, &topWorldWidgets](bool shown) {
                        if (top) top->SetTraySuppressed(shown);
                        owner->Conceal(false, shown);
                        bar->Conceal(shown);
                        if (dockWidgets) dockWidgets->Place();
                        if (topWidgets) topWidgets->Place();
                        if(topWorldWidgets)topWorldWidgets->Place();
                    };
                    // FullscreenBand: a browser or player keeps a black safe area, and the bar comes back on hover.
                    // The island stays on the band; the bar and the island are raised above it.
                    band.reveal = [&island, &top](bool shown) {
                        if (top) {
                            top->OnBlack(true);
                            top->Conceal(!shown);
                            if (shown) top->Raise();
                        }
                        if (island) {
                            ShowWindow(island->Handle(), SW_SHOWNA);
                            SetWindowPos(island->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
                    };
                    band.hold = [panel, page, centre, days, &top] {
                        return panel->Visible() || page->Visible() || centre->Visible() || days->Visible() || (top && top->CardOpen());
                    };
                    owner->fullscreenChanged = [bar, &island, &top, &band, &dockWidgets, &topWidgets, &topWorldWidgets](bool full) {
                        bar->Conceal(full);
                        if (dockWidgets) dockWidgets->Place();
                        if (topWidgets) topWidgets->Place();
                        if(topWorldWidgets)topWorldWidgets->Place();
                        HWND front = GetForegroundWindow();
                        if (top && style::companionBar) {
                            band.Hide();
                            top->ObserveFullscreen(front);
                            if (island) island->RefreshSafeArea();
                            return;
                        }
                        Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
                        if (island) {
                            band.Hide();
                            if (top) top->Conceal(full);
                            island->RefreshSafeArea();
                            ShowWindow(island->Handle(), SW_SHOWNA);
                            SetWindowPos(island->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                            return;
                        }
                        if (full && (top || island) && settings["FullscreenBand"].Bool(true) && FullscreenBand::Friendly(front)) {
                            band.Show(front, TopBar::Height(), !island);
                            return;
                        }
                        band.Hide();
                        if (top) {
                            top->OnBlack(false);
                            top->Conceal(full);
                        }
                        if (island) ShowWindow(island->Handle(), full ? SW_HIDE : SW_SHOWNA);
                    };
                }
                // The desktop overview for the dock button and Win+Tab, unless the settings keep Windows' task view.
                if (replace) {
                    overview.reset(new Overview());
                    Overview* sheet = overview.get();
                    NowBar* bar = nowBar.get();
                    sheet->prepare = [menu, apps, finder, panel, page, centre, owner, bar] {
                        owner->ClosePreviews();
                        menu->HideNow();
                        apps->HideNow();
                        finder->HideNow();
                        panel->HideNow();
                        page->HideNow();
                        centre->HideNow();
                        bar->Fold();
                    };
                    auto native = [] { return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeTaskView"].Bool(false); };
                    dock->desktopsAction = [sheet, native] {
                        if (native()) shell::WindowsKey(VK_TAB);
                        else sheet->Toggle();
                    };
                    if (control) {
                        control->taskViewKey = [sheet] { sheet->Toggle(); };
                        StartKey::SetTaskView(!native());
                    }
                }
                // Alt+Tab (the C# switcher), unless the settings keep Windows' own.
                if (replace && control) {
                    switcher.reset(new WindowSwitcher());
                    WindowSwitcher* strip = switcher.get();
                    NowBar* bar = nowBar.get();
                    Overview* sheet = overview.get();
                    strip->prepare = [menu, apps, finder, panel, page, centre, owner, bar, sheet] {
                        if (sheet) sheet->HideNow();
                        owner->ClosePreviews();
                        menu->HideNow();
                        apps->HideNow();
                        finder->HideNow();
                        panel->HideNow();
                        page->HideNow();
                        centre->HideNow();
                        bar->Fold();
                    };
                    strip->ended = [] { StartKey::SwitchEnded(); };
                    control->switchKey = [strip](int command, int value) {
                        if (command == StartKey::kSwitchCycle) strip->Cycle(value != 0);
                        else if (command == StartKey::kSwitchFinish) strip->Finish(value != 0);
                        else if (command == StartKey::kSwitchType) strip->Type(wchar_t(value));
                        else if (command == StartKey::kSwitchErase) strip->Erase();
                        else strip->Navigate(value);
                    };
                    StartKey::SetSwitcher(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeAltTab"].Bool(false));
                }
                // DockAutoHide: the taskbar's own auto-hide, put on the dock.
                // --auto-hide: the same on the preview dock, for tests.
                bool forcedHide = arguments.find(L"--auto-hide") != std::wstring::npos;
                if (replace || forcedHide) {
                    dock->panelsOpen = [menu, apps, finder, panel, page, centre] {
                        return menu->Visible() || apps->Visible() || finder->Visible() || panel->Visible() || page->Visible() || centre->Visible();
                    };
                    NowBar* strip = nowBar.get();
                    dock->shownChanged = [strip](bool shown) { strip->Conceal(!shown); };
                    dock->SetAutoHide(forcedHide || takeover::AutoHide());
                }
                // The volume and brightness bar in place of Windows' own (only as the taskbar: beside the C# app, that one does).
                if (replace) {
                    hud.reset(new Hud());
                    hud->busy = [panel] { return panel->Visible(); };
                    hud->island = [&island] { return island != nullptr; };
                    hud->islandLight = [&island](int percent) { return island && island->ShowBrightness(percent); };
                    Hud* bar = hud.get();
                    osd.reset(new OsdGate([bar] { return bar->Replace(); }));
                }
                // The settings window (the quick settings home key, --settings); what changes applies at once.
                settings.reset(new SettingsWindow());
                SettingsWindow* options = settings.get();
                for (auto* bar : {dockWidgets.get(), topWidgets.get(), topWorldWidgets.get()})
                    if (bar) bar->layoutEdited = [options] { options->Reload(); };
                NowBar* media = nowBar.get();
                options->changed = [owner, media, openSearch, makeTop, mutePopups, startKeys, &widgets, &island, &toasts, &installed, &displays, &top, &dockWidgets, &topWidgets, &topWorldWidgets](const std::string& key) {
                    if (top && (key == "ChargeAnimation" || key == "Animations"))
                        top->Refresh();
                    if (key == "SquircleIcons")
                        Icons::Clear();
                    if (displays) displays->ApplySettings();
                    if (installed && (key == "GroupAppsByStartMenu" || key == "AutoFolderApps")) installed->ApplySetting(key.c_str());
                    if (key == "DexDesktop" || key == "DesktopStyle" || key == "CompanionTopBar") {
                        style::Reload();
                        owner->ApplySettings();
                        media->Reload();
                        if(dockWidgets){dockWidgets->Reload();owner->ReserveLowerWidgets(dockWidgets->MinimumLane());}
                        makeTop();
                        if(topWidgets)topWidgets->Reload();
                        if(topWorldWidgets)topWorldWidgets->Reload();
                        // A style also turns the island on or off.
                        if (island) island->Refresh();
                        bool wanted = !style::companionBar && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DynamicIsland"].Bool(false);
                        if (wanted && !island) island = std::make_unique<Island>();
                        else if (!wanted) island.reset();
                        return;
                    }
                    if (key == "NativeStartKey" || key == "NativeSearch") {
                        startKeys();
                        return;
                    }
                    if (key == "ShowLowerBarWidgets" || key == "BarWidgets") {
                        if (dockWidgets) {
                            dockWidgets->Reload();
                            owner->ReserveLowerWidgets(dockWidgets->MinimumLane());
                        }
                        return;  // Do not interrupt an unrelated upper-bar gesture or expanded card.
                    }
                    if (key == "TopBarWidgets" || key == "TopBarWidgetsRight" || key == "TopBarWidgetMemoryExplicit" || key == "BarWidgetZone" || key == "WeatherPlace" || key == "WeatherAutoLocation") {
                        if (dockWidgets) {
                            dockWidgets->Reload();
                            owner->ReserveLowerWidgets(dockWidgets->MinimumLane());
                        }
                        if(top && (key=="TopBarWidgets" || key=="TopBarWidgetsRight" || key=="BarWidgetZone"))top->Refresh();
                        if (topWidgets) topWidgets->Reload();
                        if(topWorldWidgets)topWorldWidgets->Reload();
                        return;
                    }
                    if (key == "TopStatusBar") {
                        makeTop();
                        if (topWidgets) topWidgets->Place();
                        if(topWorldWidgets)topWorldWidgets->Place();
                        if (dockWidgets) dockWidgets->Place();
                        if (island) island->Refresh();
                        // A dock at the top stands below the bar.
                        style::Reload();
                        owner->ApplySettings();
                        media->Reload();
                        return;
                    }
                    if (key == "UIVersion" || key == "UITheme" || key == "LiquidGlass" || key == "Blur" || key == "FluidGlow" || key == "FluidGlowColor" || key == "FluidIconGlow" ||
                        key == "NativeStartButton" || key == "Animations" || key == "DockScalePercent" || key == "DockSpacing" || key == "DockEdgeGap" ||
                        key == "DockStartGap" || key == "DockInputLanguage" || key == "DockChargingColor" || key == "ShowDesktopButton" || key == "DockPowerWatts" || key == "QuickPowerWatts" ||
                        key == "QuickPowerChargeOnly" || key == "DesktopPowerLive" || key == "DesktopChargeIcon" || key == "PowerCalibration" ||
                        key == "ChargeTransitionMs" || key == "DockOutline" || key == "PanelOutline" || key == "ClickShowsPreview" ||
                        key == "RoundMaximizedWindows" || key == "MediaBesideTray" || key == "StartIconWindows" || key == "FluidMotion" || key == "FluidMotionSpeed" || key == "SliderValueNumbers" || key == "DockSearchButton" ||
                        key == "DockDesktopsButton" || key == "MaximizedBehindDock" || key == "DockEdge" || key == "DockAlignLeft" || key == "DockMonitor" || key == "DesktopPowerWatts" || key == "DuoStatusIcon" || key == "Language") {
                        style::Reload();
                        media->Reload();
                        owner->ApplySettings();
                        if (island) island->Refresh();
                        if (key == "Language") makeTop();
                        // The widgets take their material from the version and colour mode.
                        if (widgets && (key == "UIVersion" || key == "UITheme" || key == "Language")) widgets->Rebuild();
                        return;
                    }
                    if (key == "NativeNotifications" || key == "NotificationPopups") {
                        mutePopups();
                        if (toasts) toasts->Refresh();
                        return;
                    }
                    if (key == "NativeTaskView") {
                        StartKey::SetTaskView(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeTaskView"].Bool(false));
                        return;
                    }
                    if (key == "NativeAltTab") {
                        StartKey::SetSwitcher(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeAltTab"].Bool(false));
                        return;
                    }
                    if (key == "SquircleIcons") {
                        media->Reload();
                        owner->ApplySettings();
                        return;
                    }
                    if (key == "DesktopWidgets" || key == "WeatherAutoLocation" || key == "WidgetGlass" || key == "WidgetOpacity" || key == "WidgetBlur" ||
                        key == "NativeWidgetDisplays" || key == "WidgetTheme" || key == "WidgetOutline" || key == "WidgetRingThickness") {
            widgets.reset();
                        widgets.reset(new DesktopWidgets());
                        widgets->openSearch = [openSearch] { openSearch(L""); };
                        widgets->Start();
                    } else if (key == "SquircleIsland" || key == "IslandPill") {
                        if (island) island->Refresh();
                    } else if (key == "DynamicIsland") {
                        if (!style::companionBar && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DynamicIsland"].Bool(false)) island = std::make_unique<Island>();
                        else island.reset();
                        if (top) {
                            top->Refresh();
                        }
                        if (island) {
                            island->Refresh();
                        }
                    } else if (key == "ShowNowBar" || key == "NowBarStyle" || key == "NowBarLargeCover" || key == "NowBarSideCapsule" || key == "NowBarStack" || key == "NowBarOutline" || key == "NowBarMediaWidth" || key == "NowBarRound" || key == "NowBarOpen" || key == "NowBarDummy" || key == "NowBarDummyMedia" ||
                               key.rfind("Live", 0) == 0) {
                        if(key=="NowBarLargeCover" && top)top->ReloadHomePlayerMode();
                        if (key == "LivePill") {
                            pill_look::Reload();
                            if (island) island->Refresh();
                        }
                        media->Reload();
                    } else {
                        owner->ApplySettings();
                    }
                };
                auto showSettings = [menu, apps, finder, panel, page, centre, options] {
                    menu->HideNow();
                    apps->HideNow();
                    finder->HideNow();
                    panel->HideNow();
                    page->HideNow();
                    centre->HideNow();
                    options->Open();
                };
                quick->openSettings = showSettings;
                // the first-run guide once per build.
                if (replace) {
                    NoticePanel* centreForGuide = centre;
                    custom::ScheduleFirstRun({[&reading] { return reading; }, [centreForGuide] { LinkNotifications(centreForGuide); }, showSettings});
                }
                menu->SetSettings(showSettings);
                openAppSettings = showSettings;
                quick->preferenceChanged = [options](const std::string& key) {
                    if (options->changed) options->changed(key);
                    options->Reload();
                };
                if (control) control->openSettings = showSettings;
                if (control)
                    control->notificationsLinked = [replace, options](int result) {
                        auto done = outside::Result(result);
                        if (done == outside::Result::kDone) {
                            std::wstring failed = RestartApp(replace, L" --notify-access");
                            if (!failed.empty()) options->Say(loc::T(failed));
                            return;
                        }
                        const std::wstring line = loc::T(done == outside::Result::kCancelled ? L"Windows 알림 연결을 취소했습니다" : L"Windows 알림을 연결하지 못했습니다");
                        if (IsWindowVisible(options->Handle())) options->Say(line);
                        else MessageBoxW(nullptr, line.c_str(), L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
                    };
                if (control)
                    control->addWidgets = [&widgets] {
                        if (widgets) {
                            POINT at;
                            GetCursorPos(&at);
                            widgets->OpenGallery(at);
                        }
                    };
                options->state = [replace](const std::string& name) {
                    if (name == "admin") return admin::Registered();
                    if (name == "desktop-menu") return menu_entry::Present();
                    return name == "replace" && replace;
                };
                SettingsApp app{options, owner, centre, [&widgets] { return widgets.get(); }, replace};
                app.fullscreenMedia = [&screenMedia] { screenMedia.Open(nullptr); };
                app.iconEditor = [&studio, &displays, owner, media = nowBar.get()] {
                    if (!studio) {
                        studio = std::make_unique<IconStudio>();
                        studio->changed = [&displays, owner, media] {
                            Icons::Clear();
                            if (displays)
                                displays->ApplySettings();
                            media->Reload();
                            owner->ApplySettings();
                        };
                    }
                    studio->Open(style::Dark());
                };
                if (arguments.find(L"--icon-editor") != std::wstring::npos) app.iconEditor();
                options->action = [app, window = options](const std::string& name, int value) {
                    if (name == "admin" || name == "desktop-menu") return ChangeOutside(*window, name, value != 0);
                    return SettingsAction(app, name, value);
                };
                options->update = [options](bool betas, std::function<void(const std::wstring&)> done) { CheckForUpdate(*options, betas, std::move(done)); };
                options->install = [options](std::function<void(const std::wstring&, bool)> report) { InstallUpdate(*options, std::move(report)); };
                options->place = [options](const std::wstring& name, std::function<void(const std::wstring&)> done) {
                    FindWeatherPlace(*options, name, std::move(done));
                };
                if (arguments.find(L"--settings") != std::wstring::npos) showSettings();
                dock->SetNoticeAction([menu, apps, finder, panel, page, centre, windowsOwn, &top] {
                    if(style::companionBar&&top&&top->openNotices){top->openNotices();return;}
                    if (status_route::UsesWindows(status_route::Action::Notifications,windowsOwn)) {
                        menu->HideNow();
                        apps->HideNow();
                        finder->HideNow();
                        panel->HideNow();
                        page->HideNow();
                        centre->HideNow();
                        StartKey::SystemChord(status_route::Describe(status_route::Action::Notifications).systemKey);
                        return;
                    }
                    if (centre->Visible()) {
                        centre->Close();
                        return;
                    }
                    menu->HideNow();
                    apps->HideNow();
                    finder->HideNow();
                    panel->HideNow();
                    page->HideNow();
                    centre->FromTop(0);
                    centre->Open();
                });
                dock->shortcut = [owner, page, days, showSettings](const std::wstring& key) {
                    if (key == L"bluetooth" || key == L"buds") page->OpenPage(L"bluetooth");
                    else if (key == L"calendar") days->ToggleBeside(owner->StatusWindow(),style::companionBar);
                    else if (key == L"settings") showSettings();
                };
                dock->SetQuickAction([menu, apps, finder, panel, page, centre, windowsOwn, &top] {
                    if(style::companionBar&&top&&top->openQuick){top->openQuick();return;}
                    if (status_route::UsesWindows(status_route::Action::QuickSettings,windowsOwn)) {
                        menu->HideNow();
                        apps->HideNow();
                        finder->HideNow();
                        panel->HideNow();
                        page->HideNow();
                        centre->HideNow();
                        StartKey::SystemChord(status_route::Describe(status_route::Action::QuickSettings).systemKey);
                        return;
                    }
                    if (panel->Visible() || page->Visible()) {
                        panel->Close();
                        page->Close();
                        return;
                    }
                    centre->HideNow();
                    menu->HideNow();
                    apps->HideNow();
                    finder->HideNow();
                    panel->FromTop(0);
                    panel->Open();
                });
                displays = std::make_unique<DockDisplays>(*dock, *nowBar, replace, [&screenMedia](HWND from) { screenMedia.Open(from); });
                displays->beforeRebuild = [menu, apps, finder, panel, page, centre] {
                    for (LauncherPanel* open : {static_cast<LauncherPanel*>(menu), static_cast<LauncherPanel*>(apps), static_cast<LauncherPanel*>(finder),
                                                 static_cast<LauncherPanel*>(panel), static_cast<LauncherPanel*>(page), static_cast<LauncherPanel*>(centre)})
                        open->HideNow();
                };
                // The playing app's window folds into the media capsule, or the island, as it is minimised.
                if (arguments.find(L"--panel-probe") == std::wstring::npos) {
                    MediaFlight::Hooks hooks;
                    NowBar* bar = nowBar.get();
                    hooks.enabled = [&screenMedia] {
                        return style::Glass95() && style::Animations() && !screenMedia.Visible() &&
                               Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaWindowAnimation"].Bool(true);
                    };
                    hooks.media = [bar](HWND window) { return MediaCard::Plays(window, bar->PlayingApp()); };
                    hooks.target = [bar, &island, &displays, &flightBar](HMONITOR on, RECT& rect, HWND& owner) {
                        flightBar = nullptr;
                        if (island && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaFlightToIsland"].Bool(true) &&
                            island->FlightTarget(on, rect)) {
                            owner = island->Handle();
                            return true;
                        }
                        std::vector<NowBar*> bars = displays ? displays->Bars() : std::vector<NowBar*>();
                        bars.insert(bars.begin(), bar);
                        for (NowBar* each : bars) {
                            if (!each->FlightTarget(on, rect)) continue;
                            flightBar = each;
                            owner = each->Handle();
                            return true;
                        }
                        return false;
                    };
                    hooks.receive = [bar, &displays, &flightBar](double progress, POINT from) {
                        if (!flightBar) return;
                        // A monitor may have gone while the flight ran.
                        bool alive = flightBar == bar;
                        if (displays)
                            for (NowBar* each : displays->Bars()) alive = alive || each == flightBar;
                        if (alive) flightBar->FlightBump(progress, from);
                        if (progress < 0 || !alive) flightBar = nullptr;
                    };
                    auto clockChips = [&chips, &displays] {
                        auto list = displays ? displays->Chips() : std::vector<ActivityChips*>();
                        if (chips) list.insert(list.begin(), chips.get());
                        return list;
                    };
                    auto currentIsland = [&island] { return island.get(); };
                    clock_flight::KeyTarget topTarget = [&top](const auto& key, HMONITOR on, RECT& rect, HWND& owner) {
                        return top && top->ActivityFlightTarget(key, on, rect, owner);
                    };
                    auto clickedTarget = clock_flight::Targets(clockChips, currentIsland, topTarget, true);
                    activity::openSourceWindow = [target = clickedTarget, motion = hooks.enabled, &flight](const activity::Item& item) {
                        return item.sourceStarted && clock_flight::OpenBound(item, target, motion(), [&flight](HWND w, const RECT& r, HWND owner) {
                            return flight && flight->PrepareRestoreFrom(w, r, owner);
                        });
                    };
                    clock_flight::Extend(hooks, clockChips, currentIsland, clock_flight::Targets(clockChips, currentIsland, topTarget), [bar] { return !bar->PlayingApp().empty(); });
                    mediaArrivalFrom = [target = hooks.target, clockChips, &island](const std::wstring& appId, HMONITOR on, RECT& from) {
                        if (!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaWindowAnimation"].Bool(true)) return false;
                        HWND owner = nullptr;
                        if (_wcsicmp(appId.c_str(), L"Microsoft.WindowsAlarms_8wekyb3d8bbwe!App") == 0) {
                            if (island && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaFlightToIsland"].Bool(true) && island->ClockFlightTarget(on, from)) return true;
                            for (auto* each : clockChips())
                                if (each && each->FlightTarget(on, from)) return true;
                            return false;
                        }
                        if (!target(on, from, owner)) {
                            POINT at{};
                            GetCursorPos(&at);
                            from = RECT{at.x - 22, at.y - 22, at.x + 22, at.y + 22};
                        }
                        return true;
                    };
                    flight = std::make_unique<MediaFlight>(std::move(hooks));
                    MediaFlight* flying = flight.get();
                    bar->mediaChanged = [flying] { flying->Refresh(); };
                    restoringWindow = [flying](HWND window) { return flying->PrepareRestore(window); };
                    flightHolds = [flying](HWND window) { return flying->Holds(window); };
                    flying->Refresh();
                }
            }
            LaunchBloom bloom;
            openingApp = [&bloom](const Pin& pin, const RECT& icon, HWND minimized, std::function<void()> restore) {
                return bloom.Open(pin, icon, minimized, std::move(restore));
            };
            if (control) {
                control->runtimeState = [&] {
                    UINT32 state = 0x01000000 | (UINT32(style::Version()) << 8);
                    if (nowBar && nowBar->Active()) state |= 1;
                    if (nowBar && nowBar->Playing()) state |= 2;
                    if (nowBar && nowBar->Expanded()) state |= 4;
                    if (island) state |= 8;
                    if ((start && start->Visible()) || (drawer && drawer->Visible()) || (search && search->Visible()) ||
                        (quick && quick->Visible()) || (detail && detail->Visible()) || (notice && notice->Visible()) ||
                        (settings && IsWindowVisible(settings->Handle()))) state |= 16;
                    if (replace) state |= 32;
                    return state;
                };
            }
            if (dock && arguments.find(L"--dock-probe")
 != std::wstring::npos) {
                RunDockProbe(*dock);
            } else if (start && drawer && arguments.find(L"--panel-probe") != std::wstring::npos) {
                if (top) RunTopProbe(*top);
                // ONETASKBAR_PROBE_TOP: the top bar alone.
                if (!GetEnvironmentVariableW(L"ONETASKBAR_PROBE_TOP", nullptr, 0)) RunPanelProbe(*start, *drawer, *search, *quick, *detail, *notice, *banners, *nowBar, *widgets, dock.get());
                if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_MEASURE", nullptr, 0)) {
                    nowBar->Fold();
                    Log("panel-probe", "runtime-ready: panels closed, sample media in resting capsule");
                    code = RunMessageLoop();
                }
            } else {
                // Windows' rounded corners on maximized windows (RoundMaximizedWindows).
                if (replace) custom::StartWindowCorners();
                code = RunMessageLoop();
                custom::RestoreWindowCorners();
            }
            dockPinsChanged = nullptr;
            if (control) {
                control->runtimeState = nullptr;
                control->startKey = nullptr;
                control->switchKey = nullptr;
                control->taskViewKey = nullptr;
                control->desktopChanged = nullptr;
                control->trayShown = nullptr;
                control->openSettings = nullptr;
                control->notificationsLinked = nullptr;
            openAppSettings = nullptr;
            }
            switcher.reset();
            overview.reset();
            toasts.reset();
            osd.reset();
            hud.reset();
            widgets.reset();
            LauncherPanel::barArea = nullptr;
            trayPanel.reset();
            if (dock) dock->lowerLaneChanged = nullptr;
            dockWidgets.reset();
            topWorldWidgets.reset();
            topWidgets.reset();
            top.reset();
            restoringWindow = nullptr;
            flightHolds = nullptr;
            openingApp = nullptr;
            mediaArrivalFrom = nullptr;
            activity::openSourceWindow = nullptr;
            if (nowBar) {
                nowBar->widgetMediaChanged = nullptr;
                nowBar->mediaChanged = nullptr;
                nowBar->reserve = nullptr;
                nowBar->spaceChanged = nullptr;
                nowBar->placed = nullptr;
                nowBar->unfolding = nowBar->folded = nullptr;
            }
            if (dock) dock->laidOut = nullptr;
            Island::openSound = nullptr;
            Island::safeAreaChanged = nullptr;
            Island::openOutput = nullptr;
            flight.reset();
            displays.reset();
            Surface::raised = nullptr;
            chips.reset();
            nowBar.reset();
            clipboardPanel.reset();
            activity::oriel::openStash = nullptr;
            stashPanel.reset();
            custom::EndFirstRun();
            activity::Shutdown();
            calendar.reset();
            banners.reset();
            notice.reset();
            detail.reset();
            quick.reset();
            search.reset();
            drawer.reset();
            start.reset();
            dock.reset();
        }
        // Every COM object goes before COM itself: the visible parts first, then caches, then the shared devices.
        island.reset();
        control.reset();  // gives the taskbar back
        Icons::Clear();
        ClearPhone();
        wc::Compositor::Instance().Release();
        Graphics::Instance().Release();
    } catch (const HrError& error) {
        Log("app", std::string("failed: ") + error.what + " hr=" + std::to_string(long(error.hr)));
        code = 1;
    }
    activation::Shutdown();
    RoUninitialize();
    if (single) CloseHandle(single);
    return code;
}
