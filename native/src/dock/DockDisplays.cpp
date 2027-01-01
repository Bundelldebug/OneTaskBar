#include "dock/DockDisplays.h"
#include <algorithm>
#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "ui/Style.h"

namespace otb {
namespace {
std::vector<DockDisplays::Display> Screens() {
    std::vector<DockDisplays::Display> result;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM context) -> BOOL {
        auto& screens = *reinterpret_cast<std::vector<DockDisplays::Display>*>(context);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            DISPLAY_DEVICEW device{};
            device.cb = sizeof(device);
            std::wstring id = L"id:" + std::wstring(info.szDevice);
            if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME) && device.DeviceID[0]) id = L"id:" + std::wstring(device.DeviceID);
            screens.push_back({monitor, info.szDevice, (info.dwFlags & MONITORINFOF_PRIMARY) != 0, id});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}
}  // namespace

HMONITOR Dock::Monitor() const {
    MONITORINFO info{sizeof(info)};
    return fixedMonitor && GetMonitorInfoW(fixedMonitor, &info) ? fixedMonitor : style::DockMonitor();
}
Dock* Dock::Origin() const {
    return !master && selected && selected->master == this ? selected : const_cast<Dock*>(this);
}
void Dock::Select() {
    selected = this;
    style::UsePanelMonitor(Monitor());
}

std::vector<DockDisplays::Display> DockDisplays::Resolve(const std::vector<Display>& screens, const std::wstring& selection) {
    if (selection.empty())
        return screens;
    auto primary = std::find_if(screens.begin(), screens.end(), [](const auto& screen) { return screen.primary; });
    if (primary == screens.end())
        primary = screens.begin();
    if (primary == screens.end())
        return {};
    std::wstring device = selection == L"@primary" ? primary->device : selection;
    for (const auto& screen : screens)
        if (_wcsicmp(screen.device.c_str(), device.c_str()) == 0 || (!screen.id.empty() && _wcsicmp(screen.id.c_str(), device.c_str()) == 0))
            return {screen};
    return {*primary};
}
std::vector<Dock::Item> DockDisplays::OpenOn(std::vector<Dock::Item> items, const std::function<bool(HWND)>& onScreen) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const auto& item) {
        return !std::any_of(item.windows.begin(), item.windows.end(), onScreen);
    }), items.end());
    return items;
}

DockDisplays::DockDisplays(Dock& main, NowBar& bar, bool replace, std::function<void(HWND)> full)
    : primary(main), media(bar), replace(replace), fullscreen(std::move(full)) {
    primary.pinsMirror = [this] {
        for (auto& entry : others) {
            entry.dock->pins = LoadDockPins();
            entry.dock->Refresh();
        }
    };
    primary.noticeMirror = [this](int count) {
        for (auto& entry : others)
            entry.dock->SetNoticeCount(count);
    };
    primary.trayMirror = [this](bool shown) {
        for (auto& entry : others) {
            entry.dock->Conceal(entry.dock->concealedFull, shown);
            entry.media->Conceal(shown || entry.dock->concealedFull);
        }
    };
    primary.autoHideMirror = [this](bool value) {
        for (auto& entry : others)
            entry.dock->SetAutoHide(value);
    };
    media.observed = [this] {
        for (auto& entry : others)
            entry.media->Reload();
    };
    media.expanding = [this] { FoldMedia(&media); };
    active = this;
    Rebuild();
}
DockDisplays::~DockDisplays() {
    if (componentForeground) UnhookWinEvent(componentForeground);
    if (moved)
        UnhookWinEvent(moved);
    if (location)
        UnhookWinEvent(location);
    if (active == this)
        active = nullptr;
    primary.pinsMirror = nullptr;
    primary.noticeMirror = nullptr;
    primary.trayMirror = nullptr;
    primary.autoHideMirror = nullptr;
    media.observed = nullptr;
    media.expanding = nullptr;
    if (!others.empty() && beforeRebuild)
        beforeRebuild();
    others.clear();
    style::UsePanelMonitor(primary.Monitor());
}

void DockDisplays::FoldMedia(NowBar* keep) {
    if (keep != &media)
        media.Fold();
    for (auto& entry : others)
        if (entry.media.get() != keep)
            entry.media->Fold();
}

void DockDisplays::CreatePrimaryDock(auto& dock) {
    dock->master = &primary;
    dock->startAction = [this] {
        if (primary.startAction)
            primary.startAction();
    };
    dock->searchAction = [this] {
        if (primary.searchAction)
            primary.searchAction();
    };
    dock->quickAction = [this] {
        if (primary.quickAction)
            primary.quickAction();
    };
    dock->noticeAction = [this] {
        if (primary.noticeAction)
            primary.noticeAction();
    };
    dock->trayAction = [this] {
        if (primary.trayAction)
            primary.trayAction();
    };
    dock->desktopsAction = [this] {
        if (primary.desktopsAction)
            primary.desktopsAction();
    };
    dock->appsAction = [this] {
        if (primary.appsAction)
            primary.appsAction();
    };
    dock->shortcut = [this](const std::wstring& key) {
        if (primary.shortcut)
            primary.shortcut(key);
    };
    dock->panelsOpen = [this] { return primary.panelsOpen && primary.panelsOpen(); };
    dock->SetNoticeCount(primary.noticeCount);
    dock->SetAutoHide(primary.autoHide);
}

void DockDisplays::ConnectDisplayBar(auto& entry, auto& dock, auto& bar) {
    bar->monitor = [dock] { return dock->Monitor(); };
    bar->insideLeft = [dock] { return dock->StatusLeft(); };
    bar->insideChanged = [dock](float width) { dock->SetMediaInside(width); };
    dock->statusMoved = [bar] { bar->Follow(); };
    dock->mediaLeadPressed = [bar] { bar->Open(); };
    bar->statusWide = [dock] { return dock->StatusWide(); };
    bar->freeSpan = [dock](float& left, float& right) {
        if (!dock->AppsLeft() || dock->AppsRight() < 0 || dock->StatusLeft() < 0) return false;
        left = dock->AppsRight();
        right = dock->StatusLeft();
        return true;
    };
    bar->spaceChanged = [dock](float length) { dock->SetMediaSpace(length); };
    bar->openOutput = media.openOutput;
    bar->openSound = [this] {
        if (media.openSound)
            media.openSound();
    };
    bar->openFullscreen = [this, bar] {
        if (fullscreen)
            fullscreen(bar->Handle());
    };
    bar->expanding = [this, bar] { FoldMedia(bar); };
    dock->panelsOpen = [this, bar] { return (primary.panelsOpen && primary.panelsOpen()) || bar->Expanded(); };
    dock->shownChanged = [bar](bool shown) { bar->Conceal(!shown); };
    dock->fullscreenChanged = [bar](bool full) { bar->Conceal(full); };
    entry.chips = std::make_unique<ActivityChips>([bar] {
        const auto line = bar->DockLine();
        ActivityChips::Place at{line.shown, line.media, line.right, line.bottom, line.top, line.gap};
        at.origin = line.origin;
        at.centre = line.centre;
        at.middle = line.middle;
        at.roomLeft = line.roomLeft;
        at.roomRight = line.roomRight;
        at.mediaWidth = line.mediaWidth;
        return at;
    }, [dock] { return dock->Monitor(); });
}

void DockDisplays::ConnectDisplayChips(auto& entry, auto& parts, auto& dock, auto& bar) {
    auto* chips = entry.chips.get();
    bar->reserve = [chips](float gap, float playing) { return chips->Reserved(gap, playing); };
    bar->spaceChanged = [dock, chips](float length) { dock->SetMediaSpace(length + chips->SideLength(length > 0)); };
    bar->placed = [chips] { chips->Refresh(); };
    bar->unfolding = [chips] { chips->Fold(); };
    bar->folded = [chips] { chips->Fold(); };
    bar->starting = [] { activity::OpenClock(); };
    chips->changed = [bar] { bar->Reload(); };
    chips->mediaPresent = [bar] { return bar->MediaWanted(); };
    chips->raiseMedia = [bar] { bar->Raise(); };
    bar->moved = [chips] { chips->Follow(); };
    bar->slot = [chips] { return chips->MediaSlot(); };
    bar->round = [chips] { return chips->MediaRound(); };
    bar->canDrag = [chips] { return chips->CanDragMedia(); };
    bar->dragging = [chips](float offset) { chips->MediaDrag(offset); };
    bar->dragged = [chips] { chips->MediaDragEnd(); };
    chips->mediaMoved = [bar] { bar->Replace(); };
    chips->mediaOpen = [bar] { return bar->Opened(); };
    bar->yielded = [chips] { return chips->MediaYields(); };
    bar->switchTo = [chips](int direction, bool horizontal) { chips->Switch(direction, horizontal); };
    bar->stackDots = [chips] { return chips->Stacked() ? chips->Dots() : std::pair<int, int>{0, 0}; };
    bar->dotsAlpha = [chips] { return chips->DotsAlpha(); };
    dock->laidOut = [bar] {
        bar->Reload();
        bar->ReloadSoon();
    };
    chips->expanding = [this, bar] { bar->Fold(); FoldMedia(bar); };
    bar->SetDisplayAllowed(parts.media);
    bar->Conceal(primary.concealedTray);
    others.push_back(std::move(entry));
}

void DockDisplays::CreateDisplayEntry(auto& partsAt, auto& wanted, bool& watch) {
    // Old animation, appbar and backdrop owners retire before replacements are created.
    if (!others.empty() && beforeRebuild)
        beforeRebuild();
    others.clear();
    style::UsePanelMonitor(primary.Monitor());
    for (const auto& display : wanted) {
        Entry entry;
        entry.display = display;
        const auto parts = partsAt(display.handle);
        entry.dock = std::make_unique<Dock>(replace, display.handle, parts.apps, parts.status);
        Dock* dock = entry.dock.get();
        CreatePrimaryDock(dock);
        dock->Conceal(false, primary.concealedTray);
        entry.media = std::make_unique<NowBar>([dock] { return dock->StartX(); }, [dock] { return dock->Top(); }, &media);
        NowBar* bar = entry.media.get();
        ConnectDisplayBar(entry, dock, bar);
        ConnectDisplayChips(entry, parts, dock, bar);
    }
    Log("dock-displays", "secondary hosts=" + std::to_string(others.size()));
    WatchPlacement(watch);
    WatchComponents();
}

void DockDisplays::Rebuild() {
    if (rebuilding)
        return;
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto connected = Screens();
    auto plan = Plan(connected, settings["DockMonitor"].String(), settings["NowBarMonitor"].String(), settings["StatusMonitor"].String());
    if (style::dexStyle) {
        plan.erase(std::remove_if(plan.begin(), plan.end(), [](const auto& parts) { return !parts.apps; }), plan.end());
    }
    auto partsAt = [&](HMONITOR handle) {
        for (const auto& parts : plan) if (parts.display.handle == handle) return parts;
        return Parts{};
    };
    auto apply = [&](Dock& dock, NowBar& bar) {
        const auto parts = partsAt(dock.Monitor());
        dock.SetDisplayParts(parts.apps, parts.status);
        bar.SetDisplayAllowed(parts.media);
    };
    apply(primary, media);
    for (auto& entry : others) apply(*entry.dock, *entry.media);
    std::vector<Display> wanted;
    for (const auto& parts : plan) wanted.push_back(parts.display);
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [&](const auto& screen) { return screen.handle == primary.Monitor(); }), wanted.end());
    bool same = wanted.size() == others.size() && configured == primary.Monitor();
    for (size_t i = 0; same && i < wanted.size(); ++i)
        same = wanted[i].handle == others[i].display.handle && wanted[i].device == others[i].display.device;
    bool watch = connected.size() > 1 && (!wanted.empty() || settings["SecondaryDockOpenWindowsOnly"].Bool(false));
    if (same) {
        WatchPlacement(watch);
        WatchComponents();
        return;
    }
    rebuilding = true;
    struct Reset { bool& flag; ~Reset() { flag = false; } } reset{rebuilding};
    configured = primary.Monitor();
    CreateDisplayEntry(partsAt, wanted, watch);
}
void DockDisplays::WatchPlacement(bool enabled) {
    if (!enabled) {
        if (moved)
            UnhookWinEvent(moved);
        if (location)
            UnhookWinEvent(location);
        moved = location = nullptr;
    } else {
        if (!moved)
            moved = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, &Moved, 0, 0,
                                           WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!location)
            location = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, &Moved, 0, 0,
                                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
}
void DockDisplays::ApplySettings() {
    style::Reload();
    Rebuild();
    for (auto& entry : others) {
        entry.dock->ApplySettings();
        entry.media->Reload();
    }
}
void DockDisplays::RefreshIcons() {
    for (auto& entry : others) {
        if (entry.dock) entry.dock->Refresh();
    }
}
void DockDisplays::RefreshWindows() {
    if (others.empty() && !primary.localWindowsOnly)
        return;
    constexpr UINT kRefresh = WM_APP + 150;
    PostMessageW(primary.AppsWindow(), kRefresh, 0, 0);
    for (auto& entry : others)
        PostMessageW(entry.dock->AppsWindow(), kRefresh, 0, 0);
}
void CALLBACK DockDisplays::Moved(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (active && window && object == OBJID_WINDOW && child == 0 && GetAncestor(window, GA_ROOT) == window) {
        active->RefreshWindows();
        if (active->componentForeground && window == GetForegroundWindow()) active->RefreshComponentFullscreen(ExternalWindow(window));
    }
}

bool DockDisplays::CheckSelection() {
    std::vector<Display> screens{{nullptr, L"one", false}, {nullptr, L"two", true}, {nullptr, L"three", false}};
    bool valid = Resolve(screens, L"").size() == 3 && Resolve(screens, L"@primary").front().device == L"two" &&
                 Resolve(screens, L"THREE").front().device == L"three" && Resolve(screens, L"disconnected").front().device == L"two" &&
                 Resolve({}, L"@primary").empty();
    Dock::Item pinned, here, there;
    pinned.pinned = true;
    here.windows = {reinterpret_cast<HWND>(1), reinterpret_cast<HWND>(2)};
    there.windows = {reinterpret_cast<HWND>(2)};
    auto filtered = OpenOn({pinned, here, there}, [](HWND window) { return window == reinterpret_cast<HWND>(1); });
    valid = valid && filtered.size() == 1 && filtered.front().windows == here.windows;
    std::reverse(screens.begin(), screens.end());
    valid = valid && Resolve(screens, L"@primary").front().device == L"two" && Resolve(screens, L"one").front().device == L"one";
    Log("dock-displays-test", valid ? "selection/filter PASS" : "selection/filter FAIL");
    return valid;
}

bool DockDisplays::CheckRouting() {
    // Both hosts use the available screen. This checks ownership/routing, not a physical second display.
    Dock primary(false);
    bool valid = true;
    int calls = 0;
    {
        Dock secondary(false, primary.Monitor());
        secondary.master = &primary;
        primary.startAction = [&] {
            ++calls;
            valid = valid && primary.Origin() == &secondary && style::PanelMonitor() == secondary.Monitor();
        };
        secondary.startAction = [&] { primary.startAction(); };
        SendMessageW(secondary.start.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, 20));
        SendMessageW(secondary.start.Handle(), WM_LBUTTONUP, 0, MAKELPARAM(20, 20));
        Bud bud;
        valid = valid && calls == 1 && primary.PlanBud(DockPart::Start, &calls, bud);
        if (bud.release)
            bud.release();
        NowBar source([&] { return primary.StartX(); }, [&] { return primary.Top(); });
        NowBar mirror([&] { return secondary.StartX(); }, [&] { return secondary.Top(); }, &source);
        valid = valid && source.session == mirror.session && mirror.sourceBar == &source;
    }
    valid = valid && primary.Origin() == &primary;
    Log("dock-displays-test", valid ? "own-window routing/shared media PASS" : "own-window routing/shared media FAIL");
    return valid;
}
}  // namespace otb
