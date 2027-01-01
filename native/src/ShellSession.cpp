#include "StartupCommands.h"
#include <windows.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <objbase.h>
#include <roapi.h>

#include <cstdio>
#include <memory>
#include <string>

#include "ui/Loc.h"
#include "custom/PrismOverride.h"
#include "custom/Look.h"
#include "custom/ClipboardPanel.h"
#include "custom/LiveSources.h"
#include "custom/InputIndicator.h"
#include "custom/Power.h"
#include "custom/FirstRun.h"
#include "core/RustFeatures.h"
#include "core/Log.h"
#include "PanelProbe.h"
#include "MotionFilm.h"
#include "shell/WindowActivation.h"
#include "gfx/FrameClock.h"
#include "gfx/FramePacer.h"
#include "gfx/Surface.h"
#include "gfx/Graphics.h"
#include "gfx/WinComp.h"
#include "dock/TrayPanel.h"
#include "dock/FullscreenBand.h"
#include "dock/DockDisplays.h"
#include "desktop/FullscreenMedia.h"
#include "desktop/MediaFlight.h"
#include "system/TrayIcons.h"
#include "dock/Dock.h"
#include "dock/TopBar.h"
#include "dock/StatusSurfaceRoute.h"
#include "dock/CompanionHomeContent.h"
#include <string_view>
#include "ui/MediaCard.h"
#include "settings/IconStudio.h"
#include "settings/SettingsWindow.h"
#include "settings/SettingsActions.h"
#include "shell/AdminSupport.h"
#include "shell/DesktopMenuEntry.h"
#include "shell/OutsideRun.h"
#include "shell/AppControl.h"
#include "shell/Takeover.h"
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
#include "system/WindowsUpdate.h"
#include "system/ToastGate.h"
#include "launcher/AppMenu.h"
#include "launcher/AppUninstall.h"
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
#include "activity/ClockFlight.h"
#include "desktop/DesktopWidgets.h"
#include "shell/DataStore.h"
#include "shell/AppWindows.h"
#include "shell/PackageIdentity.h"
#include "launcher/QuickPanel.h"
#include "launcher/SearchPanel.h"
#include "launcher/StartMenu.h"
#include "shell/PhoneCompanion.h"
#include "shell/StartData.h"
#include "island/Island.h"
#include "launcher/StashPanel.h"
#include "activity/OrielActivities.h"
#include "dock/BarWidgets.h"
#include "ui/PillLook.h"
#include "shell/Icons.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"

using namespace otb;

// As the taskbar the popups are this app's (Windows' own are masked) unless the setting keeps Windows'.
// Own popups off (NotificationPopups) or Windows' kept (NativeNotifications): Windows' toasts stay.
void otb::startup::ReloadPopupPolicy(bool replace) {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    NoticeBanners::muted = (replace && settings["NativeNotifications"].Bool(false)) || !settings["NotificationPopups"].Bool(true);
}

// NativeStartKey / NativeSearch: which of the Windows key and Win+S stay Windows'.
void otb::startup::ReloadStartKeys() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    StartKey::SetStartKeys(!settings["NativeStartKey"].Bool(true), !settings["NativeSearch"].Bool(false));
}

namespace {
bool WindowsOwns(const char* key) {
    return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")[key].Bool(false);
}

// Session members have the same ownership and reverse destruction order as the shell startup stack.
// Callbacks either borrow these owners for the message loop or retain their original pointer snapshots.
struct ShellSession {
    const std::wstring& arguments;
    bool replace;
    std::unique_ptr<Island>& island;
    std::unique_ptr<AppControl>& control;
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

    auto BudFactory() {
        auto* owner = dock.get();
        return [owner](DockPart part) {
            return [owner, part](const void* holder, Bud& bud) { return owner->PlanBud(part, holder, bud); };
        };
    }

    auto OpenAppsAction() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        return [menu, apps, finder] {
            LauncherPanel* from = nullptr;
            if (menu->Visible()) from = menu;
            else if (finder->Visible()) from = finder;
            if (from != menu) menu->HideNow();
            if (from != finder) finder->HideNow();
            if (from) apps->OpenReplacing(*from);
            else apps->Open();
        };
    }

    auto SearchAction() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        return [menu, apps, finder](const std::wstring& text) {
            LauncherPanel* from = nullptr;
            if (menu->Visible()) from = menu;
            else if (apps->Visible()) from = apps;
            if (from != menu) menu->HideNow();
            if (from != apps) apps->HideNow();
            finder->OpenWith(text, from);
        };
    }

    auto CloseOtherPanels() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        return [menu, apps, finder, panel, page, centre](LauncherPanel* keep) {
            for (LauncherPanel* other : {static_cast<LauncherPanel*>(menu), static_cast<LauncherPanel*>(apps), static_cast<LauncherPanel*>(finder),
                                         static_cast<LauncherPanel*>(panel), static_cast<LauncherPanel*>(page), static_cast<LauncherPanel*>(centre)})
                if (other != keep) other->HideNow();
        };
    }

    auto SettingsOpener() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* options = settings.get();
        return [menu, apps, finder, panel, page, centre, options] {
            menu->HideNow();
            apps->HideNow();
            finder->HideNow();
            panel->HideNow();
            page->HideNow();
            centre->HideNow();
            options->Open();
        };
    }

    void CreateLaunchers() {
        dock.reset(new Dock(replace));
        if (replace) {
            trayPanel.reset(new TrayPanel());
            pinnedTray = std::make_shared<PinnedTraySource>();
        }
        start.reset(new StartMenu());
        Dock* owner = dock.get();
        start->SetOwnedArea([owner](POINT point) { return owner->StartContains(point); });
        drawer.reset(new AppDrawer());
        drawer->SetOwnedArea([owner](POINT point) { return owner->StartContains(point); });
        search.reset(new SearchPanel());
        SearchPanel* finder = search.get();
        finder->sourceBounds = [owner] { return owner->SearchBounds(); };
        finder->companionBounds=[&top = top]{return top?top->CompanionSlotBounds():RECT{};};
        search->SetOwnedArea([owner](POINT point) { return owner->SearchContains(point) || owner->StartContains(point); });
        // The Fluid UI: each panel unfolds from its own part of the dock (DockHost.PlanFor).
        auto budOf = BudFactory();
        start->SetBud(budOf(DockPart::Start));
        start->leftAnchor = [owner](RECT& box) { return owner->StartLeftRect(box); };
        drawer->leftAnchor = [owner](RECT& box) { return owner->StartLeftRect(box); };
        search->SetBud(budOf(DockPart::Search));
        search->leftAnchor = [owner](RECT& box) { return owner->SearchLeftRect(box); };
    }

    void ConnectLaunchers() {
        auto* apps = drawer.get();
        auto showApps = OpenAppsAction();
        auto openSearch = SearchAction();
        // One launcher screen takes another's place (in the Fluid UI its sheet changes into the next one's).
        start->SetAllApps(showApps);
        // ToggleSearch: the other launcher panels go and the search opens, with the typed text if any.
        start->SetSearch(openSearch);
        drawer->SetSearch(openSearch);
        search->SetAppScreen(showApps);
        // The installed apps are read again as the C# app does (new ones join the app screen, removed ones leave).
        if (replace) {
            installed.reset(new CatalogRefresh());
            CatalogRefresh* list = installed.get();
            auto* owner = dock.get();
            auto* menu = start.get();
            auto* finder = search.get();
            auto notifyIcons = [owner, &displays = displays, menu, apps, finder] {
                if (owner) owner->Refresh();
                if (displays) displays->RefreshIcons();
                menu->RedrawIfVisible();
                apps->RedrawIfVisible();
                finder->RedrawIfVisible();
            };
            installed->changed = [owner, &displays = displays, menu, apps, finder] {
                apps->AppsChanged();
                finder->AppsChanged();
                menu->AppsChanged();
                if (owner) owner->Refresh();
                if (displays) displays->RefreshIcons();
            };
            installed->iconsChanged = notifyIcons;
            owner->iconsChanged = notifyIcons;
            drawer->opened = [list] { list->Refresh(); };
            finder->opened = [list] { list->Refresh(); };
            onUninstallFinished = [list](const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
                std::vector<std::wstring> sources;
                if (!appId.empty()) sources.push_back(L"shell:AppsFolder\\" + appId);
                if (!target.empty()) sources.push_back(target);
                if (!executable.empty()) sources.push_back(executable);
                list->ScheduleRefresh(sources);
            };
            installed->Refresh();
        }
        start->Warm();
        drawer->Warm();
    }

    void ConnectStartButton(auto* menu, auto* apps, auto* finder) {
        // The start piece closes whichever launcher panel is open; the search button toggles the search.
        dock->SetStartAction([menu, apps, finder, &detail = detail] {
            if (WindowsOwns("NativeStartButton")) {
                menu->HideNow();
                apps->HideNow();
                finder->HideNow();
                StartKey::SystemStart();
                return;
            }
            if (detail && detail->OverStart()) {
                detail->Close();
                return;
            }
            if (apps->Visible()) {
                apps->Close();
                return;
            }
            if (finder->Visible()) {
                menu->OpenReplacing(*finder);
                return;
            }
            menu->Toggle();
        });
    }

    void ConnectDockButtons() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto showApps = OpenAppsAction();
        auto openSearch = SearchAction();
        ConnectStartButton(menu, apps, finder);
        dock->appsAction = [apps, showApps] {
            if (apps->Visible()) apps->Close();
            else showApps();
        };
        // A dock pin changed from a Start or all-apps menu: the dock reads its pins again.
        dockPinsChanged = [owner] { owner->ReloadPins(); };
        dock->SetSearchAction([finder, openSearch] {
            if (WindowsOwns("NativeSearch")) {
                finder->HideNow();
                StartKey::SystemChord('S');
                return;
            }
            if (finder->Visible()) finder->Close();
            else openSearch(L"");
        });
    }

    void CreateQuickAndNotices() {
        auto* owner = dock.get();
        auto budOf = BudFactory();
        // Quick settings from the status pill (TogglePanel): the launcher panels go at once.
        quick.reset(new QuickPanel());
        QuickPanel* panel = quick.get();
        quick->SetOwnedArea([owner](POINT point) { return owner->StatusContains(point); });
        // ShowDetail: a quick settings page takes the panel's place; its back key brings quick settings again.
        detail.reset(new DetailPanel());
        DetailPanel* page = detail.get();
        detail->SetOwnedArea([owner, page](POINT point) {
            return owner->StatusContains(point) || (page->OverStart() && owner->StartContains(point));
        });
        // In UI 9.5 quick settings and its pages are one panel: each takes the other's outline over (PanelMorph.Replace).
        start->openOutput = [page, menu = start.get()] {
            page->OpenFromStart(*menu, [page, menu] { menu->ReturnFrom(*page); });
        };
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
    }

    void CreateBanners() {
        auto* owner = dock.get();
        auto* page = detail.get();
        // New notifications pop up at the bottom right (NotificationBanners); a click opens the notification.
        banners.reset(new NoticeBanners());
        NoticeBanners* popups = banners.get();
        popups->open = [](const NotificationFeed::Item& item) {
            if (!item.appId.empty()) activation::Open(item);  // the app's own notices (the timer) open nothing
        };
        popups->inlineHome = [&top = top,&latest = latest](const NotificationFeed::Item& item){
            if(!top)return false;
            top->openInlineNotice=[&latest = latest](const std::wstring& appId,UINT32 id){
                auto found=std::find_if(latest.begin(),latest.end(),[&](const auto& current){return current.id==id&&current.appId==appId;});
                if(found!=latest.end()&&!found->appId.empty())activation::Open(*found);
            };
            return top->ShowInlineNotice(item);
        };
        popups->bar = [owner](RECT& box) { return owner->BarRect(box); };
        popups->island = [&island = island, popups](const NotificationFeed::Item& item) { return island && island->ShowNotice(item, popups->open); };
        // Galaxy Buds connecting, or Samsung's notice about them, shows in the Buds popup.
        budsPopup.reset(new BudsPopup());
        BudsPopup* card = budsPopup.get();
        card->openNotification = [](const NotificationFeed::Item& item) { activation::Open(item); };
        card->openBluetooth = [page] { page->OpenPage(L"bluetooth"); };
        card->island = [&island = island](const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open) {
            return island && island->ShowNotice(item, std::move(open));
        };
        popups->buds = [card](const NotificationFeed::Item& item) { return card->Take(item); };
    }

    void WatchNotifications() {
        auto* popups = banners.get();
        auto* card = budsPopup.get();
        if (replace) {
            buds.reset(new BudsWatcher());
            buds->connected = [card](const std::wstring& name, const std::wstring& detail) {
                if (!activity::BudsConnected(name, detail)) card->Connected(name, detail);
            };
        }
        notice->snapshot = [popups, &reading = reading, &toasts = toasts, &top = top, &latest = latest](const NotificationFeed::State& state) {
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
        if (replace) toasts.reset(new ToastGate([&reading = reading] { return reading && !NoticeBanners::muted; }));
    }

    void ConnectCalendar() {
        auto* centre = notice.get();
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
        Island::recentNotices = [&latest = latest] { return latest; };
        // the clipboard panel from the quick settings header.
        if (replace) {
            clipboard_history::Start();
            clipboardPanel.reset(new ClipboardPanel());
            ClipboardPanel* clips = clipboardPanel.get();
            clips->showQr = [this](const std::wstring& text) { search->OpenWith(L"qr " + text); };
            quick->openClipboard = [clips](HWND beside) { clips->ToggleBeside(beside); };
        }
        notice->link = [] { LinkNotifications(nullptr); };
        notice->Start();
        // Restarted after the notification connection: ask for Windows' consent right away.
        if (identity::Current() && arguments.find(L"--notify-access") != std::wstring::npos) notice->RequestAccess();
    }

    void CreateNowBar() {
        auto* owner = dock.get();
        auto* page = detail.get();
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
            nowBar->statusWide = [owner] { return owner->StatusWide(); };
            nowBar->freeSpan = [owner](float& left, float& right) {
                if (!owner->AppsLeft() || owner->AppsRight() < 0 || owner->StatusLeft() < 0) return false;
                left = owner->AppsRight();
                right = owner->StatusLeft();
                return true;
            };
        }
        Island::openSound = [page] { page->OpenPage(L"sound"); };
        nowBar->openFullscreen = [&screenMedia = screenMedia, bar = nowBar.get()] { screenMedia.Open(bar->Handle()); };
    }

    void CreateActivities() {
        auto* owner = dock.get();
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
        media->reserve = [beside](float gap, float playing) { return beside->Reserved(gap, playing); };
        media->spaceChanged = [owner, beside](float length) { owner->SetMediaSpace(length + beside->SideLength(length > 0)); };
        media->placed = [beside] { beside->Refresh(); };
        media->unfolding = [beside] { beside->Fold(); };
        media->folded = [beside] { beside->Fold(); };
        media->starting = [] { activity::OpenClock(); };
        beside->changed = [media] { media->Reload(); };
        // Now Bar items in one bar (NowBarStack).
        beside->mediaPresent = [media] { return media->MediaWanted(); };
        beside->raiseMedia = [media] { media->Raise(); };
    }

    void ConnectActivityMotion() {
        auto* owner = dock.get();
        auto* media = nowBar.get();
        auto* beside = chips.get();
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

    void ConnectDesktop() {
        auto* owner = dock.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* days = calendar.get();
        auto openSearch = SearchAction();
        quick->openFullscreen = [&screenMedia = screenMedia] { screenMedia.Open(GetForegroundWindow()); };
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
    }

    void ConnectUpperWidgets() {
        auto* days = calendar.get();
        topWidgets = std::make_unique<BarWidgets>(true, [&top = top](RECT& lane) {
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
        topWorldWidgets = std::make_unique<BarWidgets>(true, [&top = top](RECT& lane) {
            return top && top->CompanionWorldLane(lane);
        }, BarWidgets::Slot::Right);
        topWidgets->PairWith(*topWorldWidgets);
        topWidgets->openCalendar = [days] { days->ToggleTop(); };
        topWorldWidgets->openCalendar = topWidgets->openCalendar;
        for (auto* bar : {dockWidgets.get(), topWidgets.get(), topWorldWidgets.get()}) {
            bar->readMedia = [source = nowBar.get()]() -> const MediaSession::State& { return source->WidgetMedia(); };
            bar->toggleMedia = [source = nowBar.get()] { source->WidgetPlayPause(); };
        }
        nowBar->widgetMediaChanged = [&dockWidgets = dockWidgets, &topWidgets = topWidgets, &topWorldWidgets = topWorldWidgets] {
            if (dockWidgets) dockWidgets->MediaChanged();
            if (topWidgets) topWidgets->MediaChanged();
            if (topWorldWidgets) topWorldWidgets->MediaChanged();
        };
    }

    void ConnectTopDock() {
        auto* owner = dock.get();
        auto showApps = OpenAppsAction();
        top->openFullscreen = [&screenMedia = screenMedia] { screenMedia.Open(GetForegroundWindow()); };
        top->openApps = showApps;
        top->placeCompanionDockStatus=[owner](const RECT& lane){return owner->PlaceCompanionStatus(lane);};
        owner->companionStatusFootprintChanged=[&top = top,statusBar=top.get()]{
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
    }

    void ConnectTopCalendar() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* days = calendar.get();
        auto only = CloseOtherPanels();
        top->openCalendar = [days, only] {
            if (!days->Visible()) only(nullptr);
            days->ToggleTop();
        };
        days->clockOwner = [&top = top] { return top.get(); };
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
        top->openUpperFinder=[finder,menu,apps](const RECT& source){
            menu->HideNow();apps->HideNow();
            if(WindowsOwns("NativeSearch")){finder->HideNow();StartKey::SystemChord('S');}
            else finder->OpenFromUpperFinder(source);
        };
    }

    void ConnectCompanionPanels() {
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* days = calendar.get();
        auto* statusBar = top.get();
        using TopTarget=TopBar::CompanionPanel;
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
        auto beforeWidget=[&top = top,dismissTop](BarWidgets* peer) {
            if(!top || !style::companionBar)return;
            dismissTop(TopTarget::Widget);
            if(peer)peer->CloseForPeer();
        };
        if(strip)strip->beforeStudioOpen=[beforeWidget,world] {beforeWidget(world);};
        if(world)world->beforeStudioOpen=[beforeWidget,strip] {beforeWidget(strip);};
    }

    void ConnectCompanionWidgets() {
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* days = calendar.get();
        auto* statusBar = top.get();
        auto* strip = topWidgets.get();
        auto* world = topWorldWidgets.get();
        using TopTarget=TopBar::CompanionPanel;
        if (strip) strip->studioFootprintChanged=[&top = top,statusBar](const RECT&,const RECT& visible) {
            if(top.get()==statusBar)statusBar->ReflowFromStudio(false,visible);
        };
        if (world) world->studioFootprintChanged=[&top = top,statusBar](const RECT&,const RECT& visible) {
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
    }

    void ConnectTopNotices() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* statusBar = top.get();
        auto only = CloseOtherPanels();
        const auto openTopNotices = [centre, panel, page, only, menu, apps, finder,owner] {
            if (status_route::UsesWindows(status_route::Action::Notifications, WindowsOwns)) {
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
    }

    void ConnectTopQuick() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* statusBar = top.get();
        auto only = CloseOtherPanels();
        top->openQuick = [panel, page, centre, menu, apps, finder, only, statusBar,owner] {
            if (status_route::UsesWindows(status_route::Action::QuickSettings, WindowsOwns)) {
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
    }

    void ConnectHomeDetail() {
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* statusBar = top.get();
        auto only = CloseOtherPanels();
        using TopTarget=TopBar::CompanionPanel;
        page->homeSourceOwnership=[&top = top,statusBar](bool owned){if(top.get()==statusBar)statusBar->HoldCompactForDetail(owned);};
        page->homeFootprintChanged=[&top = top,statusBar](const RECT& visible){
            if(top.get()==statusBar)statusBar->ReflowFromHomeDetail(visible);
        };
        top->invokeHomeQuickAction=[panel](const std::wstring& key){panel->InvokeAction(key);};
        top->homeQuickSnapshot=[panel](){return panel->SnapshotForHome();};
        top->openHomeDetail = [&top = top,statusBar,page,only](const std::wstring& key) {
            const auto* uri=companion_home::SystemPage(key);
            if(!uri)return;
            if(status_route::UsesWindows(status_route::Action::QuickSettings, WindowsOwns)){
                only(nullptr);
                shell::Open(uri);
                return;
            }
            const RECT source=statusBar->ExpandedHomeBounds();
            if(statusBar->beforeCompanionOpen)statusBar->beforeCompanionOpen(TopTarget::Detail);
            page->OpenHomePage(key,source,[&top = top,statusBar] {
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
    }

    void ConnectTopTray() {
        auto* owner = dock.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* days = calendar.get();
        auto* strip = topWidgets.get();
        auto* world = topWorldWidgets.get();
        auto only = CloseOtherPanels();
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
    }

    void RefreshTopBar() {
        auto* owner = dock.get();
        auto* days = calendar.get();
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
        ConnectTopDock();
        ConnectTopCalendar();
        ConnectCompanionPanels();
        ConnectCompanionWidgets();
        ConnectTopNotices();
        ConnectTopQuick();
        ConnectHomeDetail();
        ConnectTopTray();
    }

    void ConnectDesktopChanges() {
        Island::safeAreaChanged = [&top = top](bool black) {
            if (top) {
                top->OnBlack(black);
                top->Raise();
            }
        };
        if (island) island->RefreshSafeArea();
        if (control) control->maintainWidgets = [&widgets = widgets] {
            if (widgets) widgets->MaintainHost();
        };
        if (control) control->desktopChanged = [&widgets = widgets, &top = top, &displays = displays, &island = island](bool force) {
            if (island) island->Refresh();
            if (displays) displays->Rebuild();
            if (widgets) widgets->RefreshDisplays(force);
            if (top) top->Refresh();
        };
    }

    void ConnectSystemKeys() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* page = detail.get();
        auto openSearch = SearchAction();
        // The Windows key and Win+S / Win+Q open this app's Start and search (including over fullscreen apps,
        // smoothly revealing the bottom dock while the panel is open and gliding it away when closed).
        control->startKey = [menu, apps, finder, page, openSearch, owner](bool searching) {
            if (searching) {
                if (finder->Visible()) {
                    finder->Close();
                } else {
                    owner->RevealFullscreen();
                    openSearch(L"");
                }
            } else if (apps->Visible()) {
                apps->Close();
            } else if (page && page->OverStart()) {
                page->Close();
            } else if (menu->Visible()) {
                menu->Close();
            } else {
                owner->RevealFullscreen();
                finder->HideNow();
                menu->Toggle();
            }
        };
    }

    void ConnectTrayAction() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        AppControl* keeper = control.get();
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
    }

    void ConnectFullscreenBand() {
        auto* owner = dock.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        auto* days = calendar.get();
        auto* bar = nowBar.get();
        control->dockKey = [owner](int index, bool another) { owner->OpenByNumber(index, another); };
        control->dockFocus = [owner](bool onStatus) { owner->TakeKeyboard(onStatus); };
        control->cornerRest = [owner, keeper = control.get()](int action) {
            if (StartKey::OverFullscreen()) return;
            if (action == Dock::kCornerOverview && keeper->taskViewKey) keeper->taskViewKey();
            else owner->RunCorner(action);
        };
        control->trayShown = [owner, bar, &top = top, &dockWidgets = dockWidgets, &topWidgets = topWidgets, &topWorldWidgets = topWorldWidgets](bool shown) {
            if (top) top->SetTraySuppressed(shown);
            owner->Conceal(false, shown);
            bar->Conceal(shown);
            if (dockWidgets) dockWidgets->Place();
            if (topWidgets) topWidgets->Place();
            if(topWorldWidgets)topWorldWidgets->Place();
        };
        // FullscreenBand: a browser or player keeps a black safe area, and the bar comes back on hover.
        // The island stays on the band; the bar and the island are raised above it.
        band.reveal = [&island = island, &top = top](bool shown) {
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
        band.hold = [panel, page, centre, days, &top = top] {
            return panel->Visible() || page->Visible() || centre->Visible() || days->Visible() || (top && top->CardOpen());
        };
    }

    void ConnectFullscreenWindows() {
        auto* owner = dock.get();
        auto* bar = nowBar.get();
        owner->fullscreenChanged = [bar, &island = island, &top = top, &band = band, &dockWidgets = dockWidgets, &topWidgets = topWidgets, &topWorldWidgets = topWorldWidgets](bool full) {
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

    void ConnectOverview() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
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
    }

    void ConnectSwitcher() {
        auto* owner = dock.get();
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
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
                if (command == StartKey::kSwitchCycle) strip->Cycle((value & 1) != 0, (value & 2) != 0);
                else if (command == StartKey::kSwitchFinish) strip->Finish(value != 0);
                else if (command == StartKey::kSwitchType) strip->Type(wchar_t(value));
                else if (command == StartKey::kSwitchErase) strip->Erase();
                else strip->Navigate(value);
            };
            StartKey::SetSwitcher(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeAltTab"].Bool(false));
        }
    }

    void ConnectAutoHideAndHud() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        // DockAutoHide: the taskbar's own auto-hide, put on the dock.
        // --auto-hide: the same on the preview dock, for tests.
        bool forcedHide = arguments.find(L"--auto-hide") != std::wstring::npos;
        if (replace || forcedHide) {
            auto* days = calendar.get();
            dock->panelsOpen = [menu, apps, finder, panel, page, centre, days] {
                return menu->Visible() || apps->Visible() || finder->Visible() || panel->Visible() ||
                       page->Visible() || centre->Visible() || (days && days->Visible());
            };
            NowBar* strip = nowBar.get();
            dock->shownChanged = [strip](bool shown) { strip->Conceal(!shown); };
            dock->SetAutoHide(forcedHide || takeover::AutoHide());
        }
        // The volume and brightness bar in place of Windows' own (only as the taskbar: beside the C# app, that one does).
        if (replace) {
            hud.reset(new Hud());
            hud->busy = [panel] { return panel->Visible(); };
            hud->island = [&island = island] { return island != nullptr; };
            hud->islandLight = [&island = island](int percent) { return island && island->ShowBrightness(percent); };
            Hud* bar = hud.get();
            osd.reset(new OsdGate([bar] { return bar->Replace(); }));
        }
    }

    bool ApplyDesktopStyle(const std::string& key) {
        auto* owner = dock.get();
        auto* media = nowBar.get();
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
            RefreshTopBar();
            if(topWidgets)topWidgets->Reload();
            if(topWorldWidgets)topWorldWidgets->Reload();
            // A style also turns the island on or off.
            if (island) island->Refresh();
            bool wanted = !style::companionBar && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DynamicIsland"].Bool(false);
            if (wanted && !island) island = std::make_unique<Island>();
            else if (!wanted) island.reset();
            return true;
        }
        return false;
    }

    bool ApplyWidgetSettings(const std::string& key) {
        auto* owner = dock.get();
        auto* media = nowBar.get();
        if (key == "NativeStartKey" || key == "NativeSearch") {
            startup::ReloadStartKeys();
            return true;
        }
        if (key == "ShowLowerBarWidgets" || key == "BarWidgets") {
            if (dockWidgets) {
                dockWidgets->Reload();
                owner->ReserveLowerWidgets(dockWidgets->MinimumLane());
            }
            return true;  // Do not interrupt an unrelated upper-bar gesture or expanded card.
        }
        if (key == "TopBarWidgets" || key == "TopBarWidgetsRight" || key == "TopBarWidgetMemoryExplicit" || key == "BarWidgetZone" || key == "WeatherPlace" || key == "WeatherAutoLocation") {
            if (dockWidgets) {
                dockWidgets->Reload();
                owner->ReserveLowerWidgets(dockWidgets->MinimumLane());
            }
            if(top && (key=="TopBarWidgets" || key=="TopBarWidgetsRight" || key=="BarWidgetZone"))top->Refresh();
            if (topWidgets) topWidgets->Reload();
            if(topWorldWidgets)topWorldWidgets->Reload();
            return true;
        }
        if (key == "TopStatusBar") {
            RefreshTopBar();
            if (topWidgets) topWidgets->Place();
            if(topWorldWidgets)topWorldWidgets->Place();
            if (dockWidgets) dockWidgets->Place();
            if (island) island->Refresh();
            // A dock at the top stands below the bar.
            style::Reload();
            owner->ApplySettings();
            media->Reload();
            return true;
        }
        return false;
    }

    bool ApplyAppearance(const std::string& key) {
        auto* owner = dock.get();
        auto* media = nowBar.get();
        if (key == "UIVersion" || key == "UITheme" || key == "LiquidGlass" || key == "Blur" || key == "FluidGlow" || key == "FluidGlowColor" || key == "FluidIconGlow" ||
            key == "NativeStartButton" || key == "Animations" || key == "DockScalePercent" || key == "DockSpacing" || key == "DockEdgeGap" ||
            key == "DockStartGap" || key == "DockInputLanguage" || key == "DockChargingColor" || key == "ShowDesktopButton" || key == "DockPowerWatts" || key == "QuickPowerWatts" ||
            key == "QuickPowerChargeOnly" || key == "PowerAverage5s" || key == "DesktopPowerLive" || key == "DesktopChargeIcon" || key == "PowerCalibration" ||
            key == "ChargeTransitionMs" || key == "DockOutline" || key == "PanelOutline" || key == "ClickShowsPreview" ||
            key == "RoundMaximizedWindows" || key == "MediaBesideTray" || key == "StartIconWindows" || key == "FluidMotion" || key == "FluidMotionSpeed" || key == "SliderValueNumbers" || key == "DockSearchButton" ||
            key == "DockDesktopsButton" || key == "HideBorderlessFullscreen" || key == "MaximizedBehindDock" || key == "DockHideCovered" || key == "DockEdge" || key == "DockAlignLeft" || key == "DockMonitor" || key == "DesktopPowerWatts" || key == "DuoStatusIcon" || key == "Language") {
            style::Reload();
            media->Reload();
            owner->ApplySettings();
            if (island) island->Refresh();
            if (key == "Language") RefreshTopBar();
            // The widgets take their material from the version and colour mode.
            if (widgets && (key == "UIVersion" || key == "UITheme" || key == "Language")) widgets->Rebuild();
            return true;
        }
        return false;
    }

    bool ApplyShellPolicy(const std::string& key) {
        auto* owner = dock.get();
        auto* media = nowBar.get();
        if (key == "NativeNotifications" || key == "NotificationPopups") {
            startup::ReloadPopupPolicy(replace);
            if (toasts) toasts->Refresh();
            return true;
        }
        if (key == "NativeTaskView") {
            StartKey::SetTaskView(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeTaskView"].Bool(false));
            return true;
        }
        if (key == "NativeAltTab") {
            StartKey::SetSwitcher(!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NativeAltTab"].Bool(false));
            return true;
        }
        if (key == "SquircleIcons") {
            media->Reload();
            owner->ApplySettings();
            return true;
        }
        return false;
    }

    void ApplySettings(const std::string& key) {
        auto* owner = dock.get();
        auto* media = nowBar.get();
        auto openSearch = SearchAction();
        if (ApplyDesktopStyle(key)) return;
        if (ApplyWidgetSettings(key)) return;
        if (ApplyAppearance(key)) return;
        if (ApplyShellPolicy(key)) return;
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
        } else if (key == "ShowNowBar" || key == "NowBarStyle" || key == "NowBarLargeCover" || key == "NowBarSideCapsule" || key == "NowBarStack" || key == "NowBarOutline" || key == prefs::kMediaWidth.key || key == prefs::kMediaWidthAuto || key == "NowBarRound" || key == "NowBarOpen" || key == "NowBarDummy" || key == "NowBarDummyMedia" ||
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
    }

    void CreateSettings() {
        auto* menu = start.get();
        auto* centre = notice.get();
        // The settings window (the quick settings home key, --settings); what changes applies at once.
        settings.reset(new SettingsWindow());
        SettingsWindow* options = settings.get();
        for (auto* bar : {dockWidgets.get(), topWidgets.get(), topWorldWidgets.get()})
            if (bar) bar->layoutEdited = [options] { options->Reload(); };
        options->changed = [this](const std::string& key) { ApplySettings(key); };
        options->visibilityChanged = [this] {
            if (dock) dock->Refresh();
            if (displays) displays->RefreshWindows();
        };
        auto showSettings = SettingsOpener();
        quick->openSettings = showSettings;
        // the first-run guide once per build.
        if (replace) {
            NoticePanel* centreForGuide = centre;
            custom::ScheduleFirstRun({[&reading = reading] { return reading; }, [centreForGuide] { LinkNotifications(centreForGuide); }, showSettings});
        }
        menu->SetSettings(showSettings);
        openAppSettings = showSettings;
        quick->preferenceChanged = [options](const std::string& key) {
            if (options->changed) options->changed(key);
            options->Reload();
        };
        if (control) control->openSettings = showSettings;
    }

    void ConnectSettingsState() {
        auto* options = settings.get();
        if (control)
            control->notificationsLinked = [replace = replace, options](int result) {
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
            control->addWidgets = [&widgets = widgets] {
                if (widgets) {
                    POINT at;
                    GetCursorPos(&at);
                    widgets->OpenGallery(at);
                }
            };
        options->state = [replace = replace](const std::string& name) {
            if (name == "admin") return admin::Registered();
            if (name == "desktop-menu") return menu_entry::Present();
            return name == "replace" && replace;
        };
    }

    void ConnectSettingsActions() {
        auto* owner = dock.get();
        auto* centre = notice.get();
        auto* options = settings.get();
        auto showSettings = SettingsOpener();
        SettingsApp app{options, owner, centre, [&widgets = widgets] { return widgets.get(); }, replace};
        app.fullscreenMedia = [&screenMedia = screenMedia] { screenMedia.Open(nullptr); };
        app.iconEditor = [&studio = studio, &displays = displays, owner, media = nowBar.get()] {
            if (!studio) {
                studio = std::make_unique<IconStudio>();
                studio->changed = [&displays = displays, owner, media] {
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
    }

    void ConnectDockNotices() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        dock->SetNoticeAction([menu, apps, finder, panel, page, centre, &top = top] {
            if(style::companionBar&&top&&top->openNotices){top->openNotices();return;}
            if (status_route::UsesWindows(status_route::Action::Notifications, WindowsOwns)) {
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
    }

    void ConnectShortcuts() {
        auto* owner = dock.get();
        auto* page = detail.get();
        auto* days = calendar.get();
        auto showSettings = SettingsOpener();
        dock->shortcut = [owner, page, days, showSettings](const std::wstring& key) {
            if (key == L"bluetooth" || key == L"buds") page->OpenPage(L"bluetooth");
            else if (key == L"calendar") days->ToggleBeside(owner->StatusWindow(),style::companionBar);
            else if (key == L"settings") showSettings();
        };
    }

    void ConnectDockQuick() {
        auto* menu = start.get();
        auto* apps = drawer.get();
        auto* finder = search.get();
        auto* panel = quick.get();
        auto* page = detail.get();
        auto* centre = notice.get();
        dock->SetQuickAction([menu, apps, finder, panel, page, centre, &top = top] {
            if(style::companionBar&&top&&top->openQuick){top->openQuick();return;}
            if (status_route::UsesWindows(status_route::Action::QuickSettings, WindowsOwns)) {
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
        displays = std::make_unique<DockDisplays>(*dock, *nowBar, replace, [&screenMedia = screenMedia](HWND from) { screenMedia.Open(from); });
        displays->beforeRebuild = [menu, apps, finder, panel, page, centre] {
            for (LauncherPanel* open : {static_cast<LauncherPanel*>(menu), static_cast<LauncherPanel*>(apps), static_cast<LauncherPanel*>(finder),
                                         static_cast<LauncherPanel*>(panel), static_cast<LauncherPanel*>(page), static_cast<LauncherPanel*>(centre)})
                open->HideNow();
        };
    }

    void ConfigureMediaTarget(MediaFlight::Hooks& hooks) {
        auto* bar = nowBar.get();
        hooks.enabled = [&screenMedia = screenMedia] {
            return style::Glass95() && style::Animations() && !screenMedia.Visible() &&
                   Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["MediaWindowAnimation"].Bool(true);
        };
        hooks.media = [bar](HWND window) { return MediaCard::Plays(window, bar->PlayingApp()); };
        hooks.target = [bar, &island = island, &displays = displays, &flightBar = flightBar](HMONITOR on, RECT& rect, HWND& owner) {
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
        hooks.receive = [bar, &displays = displays, &flightBar = flightBar](double progress, POINT from) {
            if (!flightBar) return;
            // A monitor may have gone while the flight ran.
            bool alive = flightBar == bar;
            if (displays)
                for (NowBar* each : displays->Bars()) alive = alive || each == flightBar;
            if (alive) flightBar->FlightBump(progress, from);
            if (progress < 0 || !alive) flightBar = nullptr;
        };
    }

    void ConfigureClockFlights(MediaFlight::Hooks& hooks) {
        auto* bar = nowBar.get();
        auto clockChips = [&chips = chips, &displays = displays] {
            auto list = displays ? displays->Chips() : std::vector<ActivityChips*>();
            if (chips) list.insert(list.begin(), chips.get());
            return list;
        };
        auto currentIsland = [&island = island] { return island.get(); };
        clock_flight::KeyTarget topTarget = [&top = top](const auto& key, HMONITOR on, RECT& rect, HWND& owner) {
            return top && top->ActivityFlightTarget(key, on, rect, owner);
        };
        auto clickedTarget = clock_flight::Targets(clockChips, currentIsland, topTarget, true);
        activity::openSourceWindow = [target = clickedTarget, motion = hooks.enabled, &flight = flight](const activity::Item& item) {
            return item.sourceStarted && clock_flight::OpenBound(item, target, motion(), [&flight = flight](HWND w, const RECT& r, HWND owner) {
                return flight && flight->PrepareRestoreFrom(w, r, owner);
            });
        };
        clock_flight::Extend(hooks, clockChips, currentIsland, clock_flight::Targets(clockChips, currentIsland, topTarget), [bar] { return !bar->PlayingApp().empty(); });
        mediaArrivalFrom = [target = hooks.target, clockChips, &island = island](const std::wstring& appId, HMONITOR on, RECT& from) {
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
    }

    void CreateMediaFlight() {
        // The playing app's window folds into the media capsule, or the island, as it is minimised.
        if (arguments.find(L"--panel-probe") == std::wstring::npos) {
            MediaFlight::Hooks hooks;
            NowBar* bar = nowBar.get();
            ConfigureMediaTarget(hooks);
            ConfigureClockFlights(hooks);
            flight = std::make_unique<MediaFlight>(std::move(hooks));
            MediaFlight* flying = flight.get();
            bar->mediaChanged = [flying] { flying->Refresh(); };
            restoringWindow = [flying](HWND window) { return flying->PrepareRestore(window); };
            flightHolds = [flying](HWND window) { return flying->Holds(window); };
            flying->Refresh();
        }
    }

    void SetUpDock() {
        CreateLaunchers();
        ConnectLaunchers();
        ConnectDockButtons();
        CreateQuickAndNotices();
        CreateBanners();
        WatchNotifications();
        ConnectCalendar();
        CreateNowBar();
        CreateActivities();
        ConnectActivityMotion();
        ConnectDesktop();
        ConnectUpperWidgets();
        RefreshTopBar();
        ConnectDesktopChanges();
        if (replace && control) {
            ConnectSystemKeys();
            ConnectTrayAction();
            ConnectFullscreenBand();
            ConnectFullscreenWindows();
        }
        ConnectOverview();
        ConnectSwitcher();
        ConnectAutoHideAndHud();
        CreateSettings();
        ConnectSettingsState();
        if (replace) {
            quick->KeepQuiet();
            const std::wstring notes = DataFolder() + L"\\notes.json";
            if (const int shown = otb_notes_open(notes.data(), notes.size())) Log("notes", std::to_string(shown) + " shown again");
        }
        ConnectSettingsActions();
        ConnectDockNotices();
        ConnectShortcuts();
        ConnectDockQuick();
        CreateMediaFlight();
    }

    void ConnectRuntimeState(LaunchBloom& bloom) {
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
    }

    int Pump() {
        int code = 0;
                   if (dock && arguments.find(L"--dock-probe")
        != std::wstring::npos) {
                       startup::RunDockProbe(*dock);
                   } else if (start && drawer && arguments.find(L"--panel-probe") != std::wstring::npos) {
                       if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_MOTIONS", nullptr, 0)) {
                           RunMotionFilm(FilmCast{*start, *drawer, *search, *quick, *detail, *notice, *calendar, *banners, *nowBar, *settings, *dock});
                           return 0;
                       }
                       if (top) RunTopProbe(*top);
                       // ONETASKBAR_PROBE_TOP: the top bar alone.
                       if (!GetEnvironmentVariableW(L"ONETASKBAR_PROBE_TOP", nullptr, 0)) RunPanelProbe(*start, *drawer, *search, *quick, *detail, *notice, *banners, *nowBar, *widgets, dock.get());
                       if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_MEASURE", nullptr, 0)) {
                           nowBar->Fold();
                           if (GetEnvironmentVariableW(L"ONETASKBAR_PROBE_CROWD", nullptr, 0)) Crowd(*notice);
                           Log("panel-probe", "runtime-ready: panels closed, sample media in resting capsule");
                           code = RunMessageLoop();
                       }
                   } else {
                       // Windows' rounded corners on maximized windows (RoundMaximizedWindows).
                       if (replace) custom::StartWindowCorners();
                       code = RunMessageLoop();
                       custom::RestoreWindowCorners();
                   }
        return code;
    }

    void DisconnectPanels() {
        dockPinsChanged = nullptr;
        if (control) {
            control->runtimeState = nullptr;
            control->startKey = nullptr;
            control->dockKey = nullptr;
            control->switchKey = nullptr;
            control->taskViewKey = nullptr;
            control->desktopChanged = nullptr;
            control->maintainWidgets = nullptr;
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
        onUninstallFinished = nullptr;
        if (dock) dock->iconsChanged = nullptr;
    }

    void DisconnectMedia() {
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
        // The window in use gets its own edge back.
        otb_edge_set(false, 0);
        displays.reset();
        winupdate::Stop();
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

    int Run() {
        if (arguments.find(L"--no-dock") == std::wstring::npos) SetUpDock();
        LaunchBloom bloom;
        ConnectRuntimeState(bloom);
        int code = Pump();
        DisconnectPanels();
        DisconnectMedia();
        return code;
    }
};
}  // namespace

int otb::startup::RunShell(const std::wstring& arguments, bool replace,
                           std::unique_ptr<Island>& island, std::unique_ptr<AppControl>& control) {
    ShellSession session{arguments, replace, island, control};
    return session.Run();
}
