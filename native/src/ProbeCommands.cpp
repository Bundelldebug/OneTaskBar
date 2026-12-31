#include "core/Background.h"
#include "shell/AdminTrust.h"
#include "shell/Recovery.h"
#include "shell/WindowTable.h"
#include "system/ReminderSync.h"
#include "StartupCommands.h"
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
#include "custom/LiveSources.h"
#include "custom/Power.h"
#include "core/Log.h"
#include "shell/WindowActivation.h"
#include "system/AppCatalog.h"
#include "gfx/FrameClock.h"
#include "gfx/FramePressureChecks.h"
#include "gfx/Surface.h"
#include "gfx/Graphics.h"
#include "gfx/WaveBench.h"
#include "gfx/WinComp.h"
#include "ui/TouchChecks.h"
#include "ui/IconShape.h"
#include "dock/TrayPanel.h"
#include "core/ThreadLocalChecks.h"
#include "dock/DockDisplays.h"
#include "desktop/FullscreenMedia.h"
#include "system/TrayIcons.h"
#include "system/CaptureDevices.h"
#include "dock/Dock.h"
#include "dock/TopBar.h"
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
#include "FeatureChecks.h"
#include "PanelProbe.h"
#include "launcher/AppMenu.h"
#include "launcher/AppDrawer.h"
#include "launcher/CalendarPanel.h"
#include "launcher/DetailPanel.h"
#include "ui/Draw.h"
#include "launcher/Switcher.h"
#include "launcher/QuickModel.h"
#include "launcher/QuickToggles.h"
#include "system/NotificationActivation.h"
#include "launcher/BudsPopup.h"
#include "launcher/NoticeBanners.h"
#include "system/OutputDevices.h"
#include "launcher/NoticePanel.h"
#include "launcher/NowBar.h"
#include "launcher/ActivityChips.h"
#include "activity/Activities.h"
#include "activity/ClockControls.h"
#include "desktop/DesktopWidgets.h"
#include "search/RecentApps.h"
#include "shell/DataStore.h"
#include "shell/AppWindows.h"
#include "shell/SamsungSelect.h"
#include "shell/LogonTask.h"
#include "shell/StartKey.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"
#include "shell/PhoneCompanion.h"
#include "shell/StartData.h"
#include "island/Island.h"
#include "activity/OrielActivities.h"
#include "dock/BarWidgets.h"
#include "search/SearchCommand.h"
#include "shell/Icons.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"
#include "core/CheckPart.h"

namespace otb { bool CheckLiveTray(); bool CheckTrayOverflow(); }

using namespace otb;

namespace {
int ProbeActivation() {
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

int ProbeWallpaper() {
    return wallpaper::CheckApis() ? 0 : 1;
}

int ProbeRows() {
    return settings::CheckRows() ? 0 : 1;
}

int ProbeServices() {
    return settings::CheckServices() ? 0 : 1;
}

int ProbeStartPhone() {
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

int ProbePinnedTray(bool live = false) {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = live ? CheckLiveTray() : PinnedTraySource::Check();
    Icons::Clear();
    wc::Compositor::Instance().Release();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

int ProbePowerCadence() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    const bool audio = AudioWatcher::CheckCache(), recording = CaptureDevices::Check();
    const bool title = Marquee::CheckCache();
    const bool pressure = CheckFramePressure();
    Icons::Clear();
    wc::Compositor::Instance().Release();
    Graphics::Instance().Release();
    RoUninitialize();
    return audio && recording && title && pressure ? 0 : 1;
}

int ProbeNowbarReference() {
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

int ProbeDockAlignment() {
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

int ProbeClockControls() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    const bool commands = !check_part::Rest() || clock_controls::Check();
    const bool views = ActivityChips::CheckClock();
    activity::Shutdown();
    Icons::Clear();
    wc::Compositor::Instance().Release();
    Graphics::Instance().Release();
    RoUninitialize();
    return commands && views ? 0 : 1;
}

int ProbeClockInspect() {
    const HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool inspected = clock_controls::InspectReal();
    if (SUCCEEDED(ready)) CoUninitialize();
    return inspected ? 0 : 1;
}

int ProbePrism() {
    return custom::PrismOverrideSelfTest() ? 0 : 1;
}

int ProbeLiveNotifications() {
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

int ProbeIslandReference() {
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

int ProbeActivityOutput() {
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

int ProbeDockRowMotion() {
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

int ProbeWorkArea() {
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

int ProbeDisplayParts() {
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

std::optional<int> ProbeCoreFeatures(const std::wstring& arguments) {
    if (arguments.find(L"--activation-test") != std::wstring::npos) return ProbeActivation();
    if (arguments.find(L"--wallpaper-test") != std::wstring::npos) return ProbeWallpaper();
    if (arguments.find(L"--rows-test") != std::wstring::npos) return ProbeRows();
    if (arguments.find(L"--services-test") != std::wstring::npos) return ProbeServices();
    if (arguments.find(L"--start-phone-test") != std::wstring::npos) return ProbeStartPhone();
    if (arguments.find(L"--live-tray-test") != std::wstring::npos) return ProbePinnedTray(true);
    if (arguments.find(L"--tray-overflow-test") != std::wstring::npos) return CheckTrayOverflow() ? 0 : 1;
    if (arguments.find(L"--pinned-tray-test") != std::wstring::npos) return ProbePinnedTray();
    if (arguments.find(L"--power-cadence-test") != std::wstring::npos) return ProbePowerCadence();
    if (arguments.find(L"--nowbar-reference-test") != std::wstring::npos) return ProbeNowbarReference();
    if (arguments.find(L"--dock-alignment-test") != std::wstring::npos) return ProbeDockAlignment();
    if (arguments.find(L"--clock-controls-test") != std::wstring::npos) return ProbeClockControls();
    if (arguments.find(L"--clock-inspect-test") != std::wstring::npos) return ProbeClockInspect();
    if (arguments.find(L"--prism-test") != std::wstring::npos) return ProbePrism();
    if (arguments.find(L"--live-notifications-test") != std::wstring::npos) return ProbeLiveNotifications();
    if (arguments.find(L"--island-reference-test") != std::wstring::npos) return ProbeIslandReference();
    if (arguments.find(L"--activity-output-test") != std::wstring::npos) return ProbeActivityOutput();
    if (arguments.find(L"--dock-row-motion-test") != std::wstring::npos) return ProbeDockRowMotion();
    if (arguments.find(L"--work-area-test") != std::wstring::npos) return ProbeWorkArea();
    if (arguments.find(L"--display-parts-test") != std::wstring::npos) return ProbeDisplayParts();
    return std::nullopt;
}

int ProbeAiSelect() {
    if(!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
    std::string report;
    const bool ok=ai_select::Check(report);
    std::ofstream(std::filesystem::path(DataFolder())/L"ai-select-check.txt")<<report;
    return ok?0:1;
}

int ProbeLinkedApps() {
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

int ProbeLoading() {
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

int ProbeRecentApps() {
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

int ProbeWidgetDisplays() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    bool passed = false;
    {
        DesktopWidgets checked;
        passed = checked.CheckDisplays();
    }
    RoUninitialize();
    return passed ? 0 : 1;
}

int ProbeDex() {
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

int ProbeRenderQuality() {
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

int ProbeMediaArt() {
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

int ProbeMediaLogo() {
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

int ProbeTopbarOutput() {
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

int ProbeSourceSatellites() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
    RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
    std::string report;const bool ok=TopBar::CheckSourceSatellites(report);
    std::ofstream(std::filesystem::path(DataFolder())/L"source-satellites.txt")<<report;
    Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
}

int ProbeCompanionToastRoute() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0)) return 2;
    RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
    std::string report;const bool ok=NoticeBanners::CheckHomeRoute(report);
    std::ofstream(std::filesystem::path(DataFolder())/L"companion-toast-route.txt")<<report;
    Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
}

int ProbeFixedCapsules() {
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return 2;
    RoInitialize(RO_INIT_SINGLETHREADED);Graphics::Instance().Create();wc::Compositor::Instance().Create();
    std::string report;bool ok=TopBar::CheckFixedControls(report);
    std::ofstream(std::filesystem::path(DataFolder())/L"fixed-capsules.txt")<<report;
    Icons::Clear();wc::Compositor::Instance().Release();Graphics::Instance().Release();RoUninitialize();return ok?0:1;
}

int ProbeCompanion(const std::wstring& arguments) {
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

int ProbeTopbarArt() {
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

int ProbeDockPower() {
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

int ProbeTopbarPower() {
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

int ProbeLiveCards() {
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

int ProbeIcons() {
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

std::optional<int> ProbeDesktopFeatures(const std::wstring& arguments) {
    if (arguments == L"--ai-select-test") return ProbeAiSelect();
    if (arguments.find(L"--linked-apps-test") != std::wstring::npos) return ProbeLinkedApps();
    if (arguments.find(L"--loading-test") != std::wstring::npos) return ProbeLoading();
    if (arguments.find(L"--recent-apps-test") != std::wstring::npos) return ProbeRecentApps();
    if (arguments.find(L"--widget-displays-test") != std::wstring::npos) return ProbeWidgetDisplays();
    if (arguments.find(L"--dex-test") != std::wstring::npos) return ProbeDex();
    if (arguments.find(L"--render-quality-test") != std::wstring::npos) return ProbeRenderQuality();
    if (arguments.find(L"--media-art-test") != std::wstring::npos) return ProbeMediaArt();
    if (arguments.find(L"--media-logo-test") != std::wstring::npos) return ProbeMediaLogo();
    if (arguments.find(L"--topbar-output-test") != std::wstring::npos) return ProbeTopbarOutput();
    if (arguments.find(L"--source-satellites-test") != std::wstring::npos) return ProbeSourceSatellites();
    if (arguments.find(L"--companion-toast-route-test") != std::wstring::npos) return ProbeCompanionToastRoute();
    if(arguments.find(L"--fixed-capsules-test")!=std::wstring::npos) return ProbeFixedCapsules();
    if (arguments.find(L"--companion-test") != std::wstring::npos || arguments.find(L"--calendar-origin-test") != std::wstring::npos) return ProbeCompanion(arguments);
    if (arguments.find(L"--topbar-art-test") != std::wstring::npos) return ProbeTopbarArt();
    if (arguments.find(L"--dock-power-test") != std::wstring::npos) return ProbeDockPower();
    if (arguments.find(L"--topbar-power-test") != std::wstring::npos) return ProbeTopbarPower();
    if (arguments.find(L"--live-cards-test") != std::wstring::npos) return ProbeLiveCards();
    if (arguments.find(L"--icons-test") != std::wstring::npos) return ProbeIcons();
    return std::nullopt;
}

int ProbeTouch() {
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

int ProbeOptions(const std::wstring& arguments) {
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

int ProbeNotice() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = RunNoticeTest();
    Icons::Clear();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

void CheckQuickOrder(auto& step) {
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

void CheckQuickLayout(std::string& report, auto& step) {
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
        CheckQuickOrder(step);
    }
}

void CheckDockOrder(std::string& report, auto& step) {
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
}

void CheckTileOrder(const auto& app, const auto& other, const auto& file, auto& folderOf, auto& step) {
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
}

void CheckStartFolders(const auto& app, std::string& report, auto& step) {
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
    CheckTileOrder(app, other, file, folderOf, step);
    step(layout() == before);
}

int CheckSavedData() {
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
    auto step = [&](bool ok) { report += ok ? "1" : "0"; };
    CheckStartFolders(app, report, step);
    CheckDockOrder(report, step);
    CheckQuickLayout(report, step);
    Log("data-test", report);
    return report.find('0') == std::string::npos ? 0 : 1;
}

int ProbeStartData() {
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
int ProbeBuds() {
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
int ProbeDockEdges() {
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
int ProbeThreadLifetime() {
    return CheckThreadLifetime() ? 0 : 1;
}

int ProbeReferenceMotion() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = LauncherPanel::CheckReferenceMotion();
    Icons::Clear();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

int ProbeReferenceUi() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = RunReferenceTest();
    Icons::Clear();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

std::optional<int> ProbePanelsAndData(const std::wstring& arguments) {
    if (arguments.find(L"--touch-test") != std::wstring::npos) return ProbeTouch();
    if (arguments.find(L"--options-test") != std::wstring::npos || arguments.find(L"--preferences-test") != std::wstring::npos) return ProbeOptions(arguments);
    if (arguments.find(L"--notice-test") != std::wstring::npos) return ProbeNotice();
    if (arguments.find(L"--data-test") != std::wstring::npos) return CheckSavedData();
    if (arguments.find(L"--start-data") != std::wstring::npos) return ProbeStartData();
    if (arguments.find(L"--buds-test") != std::wstring::npos) return ProbeBuds();
    if (arguments.find(L"--dock-edges-test") != std::wstring::npos) return ProbeDockEdges();
    if (arguments.find(L"--thread-lifetime-test") != std::wstring::npos) return ProbeThreadLifetime();
    if (arguments.find(L"--reference-motion-test") != std::wstring::npos) return ProbeReferenceMotion();
    if (arguments.find(L"--reference-ui-test") != std::wstring::npos) return ProbeReferenceUi();
    return std::nullopt;
}

// --flight-test: a window of our own folds into the media capsule and opens out again (no input).
int ProbeFullscreen() {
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
int ProbeFlight() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = RunFlightTest();
    Icons::Clear();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

int ProbeOutputDevices() {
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
int ProbeNowbarOrder() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    bool passed = NowBar::CheckOrder();
    Icons::Clear();
    Graphics::Instance().Release();
    RoUninitialize();
    return passed ? 0 : 1;
}

int ProbeNowbarInk() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunNowBarInkTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --cover-window=x,y,w,h: a plain window there for a second and a half, for the check of hiding while covered.
int ProbeCoverWindow(const std::wstring& arguments) {
    int x = 0, y = 0, w = 0, h = 0;
    if (swscanf(arguments.c_str() + arguments.find(L"--cover-window="), L"--cover-window=%d,%d,%d,%d", &x, &y, &w, &h) != 4) return 1;
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"One TaskBar cover test", WS_POPUP | WS_VISIBLE, x, y, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    MSG message;
    for (const ULONGLONG end = GetTickCount64() + 1500; GetTickCount64() < end; Sleep(10))
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    DestroyWindow(window);
    return 0;
}

// --compositor-bench: what a moving picture costs (no input).
int ProbeCompositor() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunCompositorBench();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --hud-test: times the volume bar (no input).
int ProbeHud() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunHudTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --loc-test: native-loc-test.txt in the data folder (no window).
int ProbeLoc() {
    bool passed = false;
    const std::wstring text = loc::Samples(&passed);
    std::string utf8(size_t(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), utf8.data(), int(utf8.size()), nullptr, nullptr);
    std::ofstream((std::filesystem::path(DataFolder()) / L"native-loc-test.txt"), std::ios::binary) << utf8;
    return passed ? 0 : 1;
}

// --launch-test: the arrival of an app opened from the dock, onto a window of its own (nothing is launched).
int ProbeLaunch() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunLaunchTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --activity-test: the live activities' clock and layout, on a test data folder only (it closes what runs).
int ProbeActivity() {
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
int ProbeBarWidgets(const std::wstring& arguments) {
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
int ProbeOriel() {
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
int ProbeChips() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunChipsTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

int ProbeIslandOrder() {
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
int ProbeIsland() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunIslandTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --band-test: the fullscreen safe area over a window of its own (no input).
int ProbeBand() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunBandTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --drop-test: the window drop previews and a window of its own placed on the left half (no input).
int ProbeDrop() {
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    RunDropTest();
    Graphics::Instance().Release();
    RoUninitialize();
    return 0;
}

// --widgets-test: the desktop widgets on a copy of the data (WidgetChecks.cpp); pictures into the report folder.
int ProbeWidgets() {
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
int ProbeApps() {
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

    // Verify LiveTarget and ReconcileAppScreen pruning/dedup/field-refresh on isolated data.
    wchar_t selfExe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfExe, MAX_PATH);
    bool ok = true;
    auto check = [&](const char* label, bool value) {
        Log("apps-test", std::string(label) + (value ? ": pass" : ": FAIL"));
        if (!value) ok = false;
    };
    const std::wstring deadExe = LegacyDataFolder() + L"\\definitely-missing-app-1a8.exe";
    check("LiveTarget existing", catalog::LiveTarget(selfExe));
    check("LiveTarget missing fixed", !catalog::LiveTarget(deadExe));
    check("LiveTarget non-local", catalog::LiveTarget(L"shell:AppsFolder\\Some.App!App"));

    Json fixture = Json::Array();
    auto makeRow = [](const std::wstring& k, const std::wstring& n, const std::wstring& t) {
        Json r = Json::Object();
        r.Set("Key", Json::Of(k));
        r.Set("Name", Json::Of(n));
        r.Set("AppID", Json::Of(k));
        r.Set("Target", t.empty() ? Json() : Json::Of(t));
        r.Set("Executable", t.empty() ? Json() : Json::Of(t));
        return r;
    };
    Json folder = Json::Object();
    folder.Set("Key", Json::Of(L"folder:dead-only"));
    folder.Set("Name", Json::Of(L"DeadFolder"));
    Json children = Json::Array();
    children.Push(makeRow(L"deleted.app", L"Deleted", deadExe));
    folder.Set("Children", std::move(children));
    fixture.Push(std::move(folder));
    fixture.Push(makeRow(L"kept.app", L"OldName", deadExe));
    fixture.Push(makeRow(L"KEPT.APP", L"Duplicate", deadExe));
    fixture.Push(makeRow(L"other.app", L"Other", selfExe));
    check("fixture layout saved", data::Save(L"apps-layout.json", fixture));
    std::vector<data::AppRef> live{
        {L"kept.app", L"NewName", L"kept.app", selfExe, selfExe},
        {L"other.app", L"Other", L"other.app", selfExe, selfExe},
    };
    check("reconcile prunes and refreshes", data::ReconcileAppScreen(live));
    Json after = Json::ReadFile(LegacyDataFolder() + L"\\apps-layout.json");
    const auto& items = after.Items();
    bool shapeOk = items.size() == 2 &&
                   items[0]["Key"].String() == L"kept.app" &&
                   items[0]["Name"].String() == L"NewName" &&
                   items[0]["Target"].String() == selfExe &&
                   items[0]["Executable"].String() == selfExe &&
                   items[1]["Key"].String() == L"other.app";
    check("reconcile removed dead folder, deduped, refreshed fields", shapeOk);
    check("reconcile idempotent", !data::ReconcileAppScreen(live));
    return ok ? 0 : 1;
}

// --update-check: asks GitHub for the newest release, stable and beta, and logs the lines the window would show.
// Fails when either answer could not be read.
int ProbeUpdateCheck() {
    bool read = true;
    for (bool betas : {false, true}) {
        std::wstring line = update::Check(betas);
        read = read && line.find(L"못했습니다") == std::wstring::npos;
        int length = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(size_t(length), '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), int(line.size()), utf8.data(), length, nullptr, nullptr);
        Log("update", utf8);
    }
    return read ? 0 : 1;
}

// --download-test: the update download's checks, on a test data folder only.
int ProbeDownload() {
    wchar_t folder[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", folder, MAX_PATH)) return 2;
    return update::DownloadSelfTest(folder) ? 0 : 1;
}

// --startup-check: asks Task Scheduler to check the sign-in task's definition; nothing is registered.
int ProbeStartupCheck() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    return logon::Validate(true) ? 0 : 1;
}

// --features-test: what the app does beyond its first version's features (FeatureChecks.h).
int ProbeFeatures() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER", nullptr, 0)) return 2;
    RoInitialize(RO_INIT_SINGLETHREADED);
    Graphics::Instance().Create();
    wc::Compositor::Instance().Create();
    std::string report;
    const bool passed = FeatureChecks::Run(report);
    Icons::Clear();
    wc::Compositor::Instance().Release();
    Graphics::Instance().Release();
    std::ofstream((std::filesystem::path(DataFolder()) / L"native-features-test.txt"), std::ios::binary) << report;
    return passed ? 0 : 1;
}

// --start-key-test: the Windows key's sequences, played without sending or reading a key.
int ProbeStartKeys() {
    std::string report;
    const bool passed = StartKey::Check(report);
    std::ofstream((std::filesystem::path(DataFolder()) / L"native-start-key-test.txt"), std::ios::binary) << report;
    return passed ? 0 : 1;
}

std::optional<int> ProbeWindowsAndServices(const std::wstring& arguments) {
    if (arguments.find(L"--fullscreen-test") != std::wstring::npos) return ProbeFullscreen();
    if (arguments.find(L"--flight-test") != std::wstring::npos) return ProbeFlight();
    if (arguments.find(L"--output-devices-test") != std::wstring::npos) return ProbeOutputDevices();
    if (arguments.find(L"--nowbar-order-test") != std::wstring::npos) return ProbeNowbarOrder();
    if (arguments.find(L"--nowbar-ink-test") != std::wstring::npos) return ProbeNowbarInk();
    if (arguments.find(L"--cover-window=") != std::wstring::npos) return ProbeCoverWindow(arguments);
    if (arguments.find(L"--compositor-bench") != std::wstring::npos) return ProbeCompositor();
    if (arguments.find(L"--hud-test") != std::wstring::npos) return ProbeHud();
    if (arguments.find(L"--reminder-sync-test") != std::wstring::npos) return google_tasks::ReminderSyncSelfTest() ? 0 : 1;
    if (arguments.find(L"--admin-trust-test") != std::wstring::npos) return admin::trust::SelfTest() ? 0 : 1;
    if (arguments.find(L"--window-table-test") != std::wstring::npos) return window_table::SelfTest() ? 0 : 1;
    if (arguments.find(L"--recovery-test") != std::wstring::npos) return recovery::SelfTest() && background::SelfTest() ? 0 : 1;
    if (arguments.find(L"--loc-test") != std::wstring::npos) return ProbeLoc();
    if (arguments.find(L"--launch-test") != std::wstring::npos) return ProbeLaunch();
    if (arguments.find(L"--activity-test") != std::wstring::npos) return ProbeActivity();
    if (arguments.find(L"--bar-widgets-test") != std::wstring::npos) return ProbeBarWidgets(arguments);
    if (arguments.find(L"--oriel-test") != std::wstring::npos) return ProbeOriel();
    if (arguments.find(L"--chips-test") != std::wstring::npos) return ProbeChips();
    if (arguments.find(L"--island-order-test") != std::wstring::npos) return ProbeIslandOrder();
    if (arguments.find(L"--island-test") != std::wstring::npos) return ProbeIsland();
    if (arguments.find(L"--band-test") != std::wstring::npos) return ProbeBand();
    if (arguments.find(L"--features-test") != std::wstring::npos) return ProbeFeatures();
    if (arguments.find(L"--start-key-test") != std::wstring::npos) return ProbeStartKeys();
    if (arguments.find(L"--drop-test") != std::wstring::npos) return ProbeDrop();
    if (arguments.find(L"--widgets-test") != std::wstring::npos) return ProbeWidgets();
    if (arguments.find(L"--apps-test") != std::wstring::npos) return ProbeApps();
    if (arguments.find(L"--update-check") != std::wstring::npos) return ProbeUpdateCheck();
    if (arguments.find(L"--download-test") != std::wstring::npos) return ProbeDownload();
    if (arguments.find(L"--startup-check") != std::wstring::npos) return ProbeStartupCheck();
    return std::nullopt;
}
}  // namespace

std::optional<int> otb::startup::RunProbeCommand(const std::wstring& arguments) {
    if (auto result = ProbeCoreFeatures(arguments)) return result;
    if (auto result = ProbeDesktopFeatures(arguments)) return result;
    if (auto result = ProbePanelsAndData(arguments)) return result;
    if (auto result = ProbeWindowsAndServices(arguments)) return result;
    return std::nullopt;
}
