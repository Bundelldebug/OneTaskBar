#include "dock/CompanionClock.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "system/SoundFile.h"
#include "ui/Loc.h"
#include "dock/Dock.h"
#include "launcher/FolderPanel.h"
#include "launcher/GroupPanel.h"
#include "shell/SamsungSelect.h"
#include "launcher/AppMenu.h"
#include "search/SearchCommand.h"
#include "search/SettingsCatalog.h"
#include "shell/Takeover.h"
#include "dock/DexLayout.h"
#include "shell/AdminSupport.h"
#include "shell/StartKey.h"
#include "dock/DockDisplays.h"

#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <cwctype>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include "core/Background.h"
#include "shell/WindowTable.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/RustCore.h"
#include "core/RustFeatures.h"
#include "custom/ClipboardPanel.h"
#include "ui/Tip.h"
#include "core/ThreadLocal.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "shell/Icons.h"
#include "shell/IconLoader.h"
#include "system/AudioWatcher.h"
#include "ui/ScreenLuminance.h"
#include "dock/UpdateMenu.h"
#include "system/WindowsUpdate.h"
#include "system/WifiWatcher.h"
#include "ui/BatteryPill.h"
#include "dock/DuoStatus.h"
#include "ui/Draw.h"
#include "shell/AppGroups.h"
#include "shell/DataStore.h"
#include "shell/SnapGroups.h"
#include "shell/StartData.h"
#include "shell/WebAppId.h"
#include "ui/GlassMenu.h"
#include "custom/LiveSources.h"
#include "custom/SeenStore.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"
#include "custom/InputIndicator.h"
#include "custom/Power.h"
#include "desktop/MediaFlight.h"
#include "custom/Look.h"
#include <cmath>

namespace otb {

namespace {
// DIPs, the C# dock's own numbers (DockLayout in Shell.cs, DockHost in Windows.cs):
// - apps pill 44 high, items every 46 from x 52 (the search button is 42 wide at x 10), a 12 gap before running
//   apps that are not pinned, width = 52 + 46 per item + 22, centred on the screen;
// - icon 30 at y 5 (canvas 42 centred, icon margin 4), dot 4x4 at y 37 (12 wide and opaque for the front app);
// - divider 1x24 at y 10, 6 after the last pin;
// - start piece 40x40 at 2 below the pill's top, its right edge 12 left of the pill;
// - status = StatusSize (282 on a wide screen, narrower with a shorter clock) + 24 per extra item, 12 from the right
//   edge, columns 7 | tray 32 | quick * | battery 58 | extra 24 each | clock 94 (82 time only, 76 date only) | 7;
// - 12 above the screen edge, capsule corners (CornerRadius 22).
constexpr float kHeight = style::kDockThickness, kItem = kAppPitch, kIcon = 30, kSearchX = 10, kSearchWidth = 42, kGroupGap = kAppGroupGap;
constexpr float kTrailing = 22, kDividerGap = 6, kStartSize = 40, kStartGap = 12, kBottom = 12;
constexpr float kRadius = 22, kStatusInset = 7, kTrayWidth = 32;
constexpr float kHoverScale = 1.08f;
constexpr UINT_PTR kFullscreenCheck = 0x6192, kCoverPending = 0x6193;
constexpr UINT_PTR kClockTimer = 1, kWifiTimer = 2, kInkTimer = 3, kBoltTimer = 6;
// The apps' window: signals looked at again, and what happens a moment after the last event.
constexpr UINT_PTR kSignalTimer = 41, kSettleTimer = 7, kIconTimer = 47, kAttentionTimer = 0x6194;
constexpr UINT kSignalMs = 700, kAttentionMs = 50;
constexpr UINT kDisplayMessage = WM_APP + 150, kIconMessage = WM_APP + 240;
// What a shell hook says beside HSHELL_*: the same codes with HSHELL_HIGHBIT.
constexpr WPARAM kShellFlash = HSHELL_REDRAW | HSHELL_HIGHBIT, kShellRudeActivated = HSHELL_WINDOWACTIVATED | HSHELL_HIGHBIT;
constexpr UINT kInkMessage = WM_APP + 43, kInputMessage = WM_APP + 241;
// The status pill's left columns (the right ones follow its width, Dock::Layout).
constexpr float kTrayX = kStatusInset, kQuickX = kTrayX + kTrayWidth;

// DockStatusItems.Choices: key and glyph.
const char* ShortcutGlyph(const std::wstring& key) {
    if (key == L"bluetooth") return "bluetooth";
    if (key == L"buds") return "earbuds";
    if (key == L"calendar") return "calendar";
    if (key == L"capture") return "screenshot";
    if (key == L"manager" || key == L"cpu" || key == L"memory" || key == L"network") return "task-manager";
    if (key == L"settings") return "home";
    if (key == L"touch-keyboard") return "keyboard";
    if (key == L"cast") return "cast";
    if (key == L"desktop") return "show-desktop";
    return nullptr;
}

void OpenTouchKeyboard() {
    PWSTR common = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesCommon, 0, nullptr, &common)))
        ShellExecuteW(nullptr, L"open", (std::wstring(common) + L"\\microsoft shared\\ink\\TabTip.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    CoTaskMemFree(common);
}

void SendWinKey(WORD key) {
    INPUT keys[4]{};
    for (auto& entry : keys) entry.type = INPUT_KEYBOARD;
    keys[0].ki.wVk = VK_LWIN;
    keys[1].ki.wVk = key;
    keys[2].ki.wVk = key;
    keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
    keys[3].ki.wVk = VK_LWIN;
    keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, keys, sizeof(INPUT));
}
constexpr UINT kRefreshMessage = WM_APP + 41;

// The ink of the piece being drawn: white, or the C# Paint.OnLight rgb(25,34,30) over a light backdrop (DockAdaptiveInk).
bool inkDark = false;
D2D1_COLOR_F Ink(float alpha = 1) {
    return dock_look::Ink(inkDark ? 1.f : 0.f, alpha);
}

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

// Glass background shared by the three pieces (capsule corners).
void Plate(ID2D1DeviceContext* context, const D2D1_RECT_F& box) { material::DockPlate(context, box, kRadius); }

bool OnBattery() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
}

// The installed apps as Start, all apps and search know them (Data\apps.json): ids and names, read again when the file
// changes (looked at no more than every 2 s).
struct DockCatalog {
    std::map<std::wstring, std::wstring> byId, byName;
    FILETIME written{};
    ULONGLONG checked = 0;
};
const DockCatalog& Catalog() {
    static DockCatalog catalog;
    const ULONGLONG now = GetTickCount64();
    if (catalog.checked && now - catalog.checked < 2000) return catalog;
    catalog.checked = now;
    const std::wstring path = LegacyDataFolder() + L"\\apps.json";
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) || CompareFileTime(&info.ftLastWriteTime, &catalog.written) == 0) return catalog;
    catalog.written = info.ftLastWriteTime;
    catalog.byId.clear();
    catalog.byName.clear();
    const Json apps = Json::ReadFile(path);  // kept alive: Items() refers into it
    for (const auto& row : apps.Items()) {
        std::wstring id = row["AppID"].String(), name = row["Name"].String();
        if (id.empty()) continue;
        catalog.byId.emplace(Lower(id), id);
        while (!name.empty() && iswspace(name.back())) name.pop_back();
        while (!name.empty() && iswspace(name.front())) name.erase(name.begin());
        if (!name.empty()) catalog.byName.emplace(Lower(name), id);
    }
    return catalog;
}

// The catalog id of a pin, so the dock shows the very icon Start, all apps and search show (and the icon editor's rule
// for it): its own id, File Explorer's, or a pinned shortcut's name. Empty when the catalog does not know it.
std::wstring CatalogId(const Pin& pin) {
    const auto& catalog = Catalog();
    if (!pin.appId.empty()) {
        auto found = catalog.byId.find(Lower(pin.appId));
        if (found != catalog.byId.end()) return found->second;
    }
    if (custom::IsExplorerPin(pin)) {
        auto found = catalog.byId.find(L"microsoft.windows.explorer");
        if (found != catalog.byId.end()) return found->second;
    }
    // only a pinned shortcut is looked up by name (an open window's title is not an app's name).
    if (!pin.target.empty()) {
        std::wstring stem = pin.target.substr(pin.target.find_last_of(L"\\/") + 1);
        if (auto dot = stem.find_last_of(L'.'); dot != std::wstring::npos) stem.resize(dot);
        for (const std::wstring& name : {stem, pin.name}) {
            auto found = catalog.byName.find(Lower(name));
            if (!name.empty() && found != catalog.byName.end()) return found->second;
        }
    }
    return {};
}
}  // namespace

std::wstring ShortcutName(const std::wstring& key) {
    static const std::pair<const wchar_t*, const wchar_t*> names[] = {{L"bluetooth", L"블루투스"}, {L"buds", L"Galaxy Buds"}, {L"calendar", L"달력"},
        {L"capture", L"화면 캡처"}, {L"manager", L"작업 관리자"}, {L"settings", L"One TaskBar 설정"}, {L"touch-keyboard", L"터치 키보드"}, {L"cast", L"캐스트"},
        {L"desktop", L"바탕화면 보기"}};
    for (const auto& [id, name] : names)
        if (key == id) return loc::T(name);
    return {};
}

std::wstring DockIconIdentity(const Pin& pin) {
    if (PlaceOf(pin) == Place::Group) return groups::Of(pin.target).apps.empty() ? L"" : DockIconIdentity(groups::Of(pin.target).apps.front().pin);
    if (PlaceOf(pin) != Place::None) return pin.target;
    std::wstring id = CatalogId(pin);
    return id.empty() ? pin.Identity() : id;
}

std::wstring DockIconSource(const Pin& pin) {
    // Where only one picture fits (dragging, the overflow) a group shows its first app.
    if (PlaceOf(pin) == Place::Group) {
        const auto& apps = groups::Of(pin.target).apps;
        return apps.empty() ? L"" : DockIconSource(apps.front().pin);
    }
    if (PlaceOf(pin) != Place::None) return pin.target;
    // The app's catalog entry first, as StartTile::IconSource does: the same picture in the dock and in Start.
    if (std::wstring id = CatalogId(pin); AppsFolderId(id)) return L"shell:AppsFolder\\" + id;
    // A packaged app (Package!App) is found in the apps folder by its id. Any other id ("Internet", "Chrome._crx_..",
    // "Samsung.OneUI9.Viewer") is often not in that folder at all, and then the pin showed no icon: its shortcut (which
    // carries a web app's own icon) or its executable comes first, the apps-folder id only when nothing else is known.
    if (!pin.appId.empty() && pin.appId.find(L'\\') == std::wstring::npos && pin.appId.find(L'!') != std::wstring::npos) return L"shell:AppsFolder\\" + pin.appId;
    if (!pin.target.empty()) return pin.target;
    // an open app that is not pinned (a web app's window carries its own id): the apps folder gives that web app's icon.
    if (!pin.appId.empty() && pin.appId.find(L'\\') == std::wstring::npos) return L"shell:AppsFolder\\" + pin.appId;
    return pin.executable;
}

float Dock::SlideOf(const std::wstring& key) const {
    auto found = slides.find(key);
    return found == slides.end() ? 0.f : found->second.value;
}

Dock::Dock(bool replace, HMONITOR monitor, bool showApps, bool showStatus, std::function<int(bool&)> source)
    : fixedMonitor(monitor), replace(replace), displayApps(showApps), displayStatus(showStatus),
      start(L"One TaskBar · start", false, true),
      apps(L"One TaskBar · apps", false, true),
      status(L"One TaskBar · status", false, true) {
    tileDocks.push_back(this);
    powerReader = std::move(source);
    for (Surface* piece : {&start, &apps, &status}) piece->SetDockGlass();
    pins = LoadDockPins();
    apps.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return AppsMessage(m, w, l, r); });
    start.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StartMessage(m, w, l, r); });
    status.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StatusMessage(m, w, l, r); });
    OfferAccess();
    previews.pull = [this](HWND window, POINT at, WindowPreviews::Pull what) { PullWindow(window, at, what); };
    shellHook = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterShellHookWindow(apps.Handle());
    // Poll app badges/progress cheaply; repaint only when a signal changes or attention pulses.
    SetTimer(apps.Handle(), kSignalTimer, kSignalMs, nullptr);
    audio.reset(new AudioWatcher(status.Handle()));
    otb_battery_watch(status.Handle());
    audio->Read(volume, muted);
    wifi.reset(new WifiWatcher(status.Handle()));
    ReadWifi();
    if (!master && displayStatus) {
        winupdate::Start(status.Handle(), kUpdateMessage);
    }
    if (!master && displayApps) {
        shellIconWatch = Icons::WatchShellChanges(apps.Handle(), kIconMessage);
    }
    ReadSettings();
    Refresh();
    AcceptFiles();
    if (displayApps) apps.Show();
    ShowSides();
    ScheduleClock();
    SampleInk();
}

Dock::~Dock() {
    std::erase(tileDocks, this);
    otb_cover_watch(apps.Handle(), 0, nullptr, 0);
    icon_loader::Forget(apps.Handle());
    if (shellIconWatch) {
        Icons::UnwatchShellChanges(shellIconWatch);
        shellIconWatch = 0;
    }
    if (!master && displayStatus) {
        custom::WatchInputLabel(nullptr, 0);
        winupdate::Stop();
    }
    pinnedTray.Detach();
    if (selected == this) selected = nullptr;
    for (const void* key : {static_cast<const void*>(&apps), static_cast<const void*>(&start), static_cast<const void*>(&status),
                            static_cast<const void*>(&slides), static_cast<const void*>(&charge), static_cast<const void*>(&duoPhase)})
        FrameClock::Instance().Stop(key);
    FrameClock::Instance().Stop(&loadingTimer);
    FrameClock::Instance().Stop(&slideAway);
    FrameClock::Instance().Stop(&rowKey);
    FrameClock::Instance().Stop(&dockDragHold);
    if (edge) DestroyWindow(edge);
    DeregisterShellHookWindow(apps.Handle());
    Reserve(0);
}

void Dock::ReloadPins() {
    if (master) {
        master->ReloadPins();
        return;
    }
    pins = LoadDockPins();
    Refresh();
    if (pinsMirror) pinsMirror();
}

Dock::Item* Dock::OwnerById(auto& next, auto& window) {
    Item* owner = nullptr;
    // Pass 1: exact AppUserModelID or canonical browser PWA ID match (Issue 37).
    // Always takes precedence over executable matching so a pinned PWA never steals browser windows or vice versa.
    for (auto& item : next) {
        const bool sameWeb = webapp::SameWebApp(item.pin.appId, item.pin.target, item.pin.executable,
                                                window.appId, L"", window.executable);
        const bool sameId = !item.pin.appId.empty() && !window.appId.empty() && Lower(item.pin.appId) == Lower(window.appId);
        if (sameWeb || sameId) {
            owner = &item;
            if (!window.executable.empty() && !item.pin.executable.empty() &&
                !webapp::IsProxyBrowserExe(item.pin.executable) &&
                Lower(item.pin.executable) != Lower(window.executable)) {
                item.pin.executable = window.executable;
            }
            break;
        }
    }
    return owner;
}

Dock::Item* Dock::OwnerByProgram(auto& next, auto& window, bool winWeb) {
    Item* owner = nullptr;
    for (auto& item : next) {
        const bool pinWeb = webapp::IsWebApp(item.pin.appId, item.pin.target, item.pin.executable);
        if (pinWeb || winWeb) continue;
        const bool sameExe = !item.pin.executable.empty() &&
                             (Lower(item.pin.executable) == Lower(window.executable) ||
                              Lower(Icons::ResolveUpdatedPath(item.pin.executable)) == Lower(window.executable));
        const bool explorer = item.pinned && custom::IsExplorer(window.appId, window.executable) && custom::IsExplorerPin(item.pin);
        if (sameExe || explorer) {
            owner = &item;
            if (!window.executable.empty() && !item.pin.executable.empty() && Lower(item.pin.executable) != Lower(window.executable)) {
                item.pin.executable = window.executable;
            }
            break;
        }
    }
    return owner;
}

Dock::Item* Dock::OwnerRunning(auto& next, auto& window, bool winWeb) {
    Item* owner = nullptr;
    for (auto& item : next) {
        if (item.pinned) continue;
        const bool pinWeb = webapp::IsWebApp(item.pin.appId, item.pin.target, item.pin.executable);
        if (pinWeb || winWeb) {
            if (webapp::SameWebApp(item.pin.appId, item.pin.target, item.pin.executable,
                                   window.appId, L"", window.executable)) {
                owner = &item;
                break;
            }
            continue;
        }
        if (Lower(item.pin.executable) == Lower(window.executable) && Lower(item.pin.appId) == Lower(window.appId)) {
            owner = &item;
            break;
        }
    }
    return owner;
}

void Dock::MatchPinnedApps(auto& next, auto& window) {
    const bool winWeb = webapp::IsWebApp(window.appId, L"", window.executable);
    Item* owner = OwnerById(next, window);
    // Pass 2: executable / File Explorer match for non-web-app entries only.
    if (!owner) {
        owner = OwnerByProgram(next, window, winWeb);
    }
    if (!owner) {
        // A running app that is not pinned goes after the pins, one item per app.
        owner = OwnerRunning(next, window, winWeb);
    }
    if (!owner) {
        Pin pin;
        pin.name = window.title;
        pin.appId = window.appId;
        pin.executable = window.executable;
        pin.key = window.appId.empty() ? window.executable : window.appId;
        next.push_back(Item{pin, {}, false});
        owner = &next.back();
    }
    owner->windows.push_back(window.handle);
    if (window.started && (!owner->started || window.started < owner->started)) owner->started = window.started;
}

void Dock::ApplyRuntimeOrder(auto& next) {
    // A window on any monitor ends the launch. The async shell call owns only its token, never the dock.
    for (const auto& item : next)
        if (!item.windows.empty()) launching.erase(item.pin.key);
    if (localWindowsOnly) {
        HMONITOR here = Monitor();
        next = DockDisplays::OpenOn(std::move(next), [here](HWND window) {
            return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == here;
        });
    }
    // Pins follow the saved dock order (unknown keys keep their place at the end), then come the running apps that
    // are not pinned, after the divider, in RuntimeDockOrder: kept slots first, newcomers by process start.
    std::stable_sort(next.begin(), next.end(), [](const Item& a, const Item& b) { return DockRank(a.pin.key) < DockRank(b.pin.key); });
    auto middle = std::stable_partition(next.begin(), next.end(), [](const Item& item) { return item.pinned; });
    std::vector<std::wstring> present;
    for (auto it = middle; it != next.end(); ++it) present.push_back(Lower(it->pin.key));
    runtimeOrder.erase(std::remove_if(runtimeOrder.begin(), runtimeOrder.end(),
                                      [&](const std::wstring& key) { return std::find(present.begin(), present.end(), key) == present.end(); }),
                       runtimeOrder.end());
    std::vector<const Item*> newcomers;
    for (auto it = middle; it != next.end(); ++it)
        if (std::find(runtimeOrder.begin(), runtimeOrder.end(), Lower(it->pin.key)) == runtimeOrder.end()) newcomers.push_back(&*it);
    std::stable_sort(newcomers.begin(), newcomers.end(), [](const Item* a, const Item* b) {
        auto at = [](const Item* item) { return item->started ? item->started : ~0ull; };
        return at(a) < at(b);
    });
    for (const auto* item : newcomers) runtimeOrder.push_back(Lower(item->pin.key));
    auto slot = [&](const Item& item) { return std::find(runtimeOrder.begin(), runtimeOrder.end(), Lower(item.pin.key)) - runtimeOrder.begin(); };
    std::stable_sort(middle, next.end(), [&](const Item& a, const Item& b) { return slot(a) < slot(b); });
    all = std::move(next);
    items = all;
}

bool Dock::IsOwnProcessItem(const Item& item) {
    const DWORD self = GetCurrentProcessId();
    for (HWND window : item.windows) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == self) return true;
    }
    return false;
}

void Dock::NoteClosed(const std::vector<Item>& next) {
    const auto explorer = [](const Item& item) { return custom::IsExplorer(item.pin.appId, item.pin.executable.empty() ? item.pin.target : item.pin.executable); };
    const auto running = [&](const std::wstring& key) {
        return std::any_of(next.begin(), next.end(), [&](const Item& item) { return !item.windows.empty() && _wcsicmp(item.pin.key.c_str(), key.c_str()) == 0; });
    };
    for (const auto& item : all) {
        if (item.windows.empty() || PlaceOf(item.pin) != Place::None || IsOwnProcessItem(item) || explorer(item) || running(item.pin.key)) continue;
        // Only out of sight (the tray, another desktop) is not closed.
        if (std::any_of(item.windows.begin(), item.windows.end(), [](HWND window) { return IsWindow(window); })) continue;
        std::erase_if(closedApps, [&](const Item& one) { return _wcsicmp(one.pin.key.c_str(), item.pin.key.c_str()) == 0; });
        closedApps.insert(closedApps.begin(), item);
        closedApps.front().windows.clear();
        if (closedApps.size() > 8) closedApps.pop_back();
    }
    // Folders are told apart by what their windows show: File Explorer is asked when any of its windows changed.
    const auto folders = std::find_if(next.begin(), next.end(), [&](const Item& item) { return !item.windows.empty() && explorer(item); });
    std::wstring titles;
    if (folders != next.end())
        for (HWND window : folders->windows) {
            wchar_t title[200] = L"";
            InternalGetWindowText(window, title, 200);
            titles += std::to_wstring(reinterpret_cast<ULONG_PTR>(window)) + title + L"\n";
        }
    if (titles != folderTitles) {
        folderTitles = std::move(titles);
        otb_folders_changed();
    }
}

std::vector<Dock::Item> Dock::Closed() const {
    std::vector<Item> closed;
    for (const auto& one : closedApps)
        if (std::none_of(all.begin(), all.end(), [&](const Item& item) { return !item.windows.empty() && _wcsicmp(item.pin.key.c_str(), one.pin.key.c_str()) == 0; })) closed.push_back(one);
    return closed;
}

void Dock::Refresh() {
    if (!displayApps) {
        Layout();
        return;
    }
    // A dragged row is not rebuilt under the pointer; the drop refreshes it.
    if (!dragKey.empty()) return;
    foreground = GetForegroundWindow();
    shownWindows = window_table::Latest();
    const auto& windows = *shownWindows;
    std::vector<Item> next;
    for (const auto& pin : pins) next.push_back(Item{pin, {}, true});
    for (const auto& window : windows) {
        MatchPinnedApps(next, window);
    }
    if (!master) {
        NoteClosed(next);
        otb_screens_note();
    }
    ApplyRuntimeOrder(next);
    // The row as it now stands, logged when it changes (probes find items by name from it).
    std::string order;
    for (const auto& item : items) order += Narrow(item.pin.name) + (item.windows.empty() ? "" : "*") + "|";
    if (order != loggedOrder) {
        loggedOrder = order;
        Log("dock-order", order);
        if (!master) snap_groups::Observe();
    }
    Layout();
    DrawApps();
}

void Dock::MeasureStatusClock(float& screenWidth) {
    // DockLayout.StatusSize and the columns from the right.
    bool connected = false;
    // PowerDisplay.Slot: 58 for a battery, 78 for a typed-in wattage.
    // a 54 battery slot, a capsule of at most 252, and the clock pulled up to 15 towards
    // the battery (the capsule that much shorter) as far as its widest text still fits.
    powerWidth = duoStatus ? 0.f : ReadBattery(connected) >= 0 ? 54.f : desktopWatts > 0 ? 78.f : 0.f;
    clockWidth = clockMode == 1 ? 82.f : clockMode == 2 ? 76.f : 94.f;
    {
        float widest = std::max(clockMode == 2 ? 0.f : draw::TextWidth(seconds ? L"오후 12:59:59" : L"오후 12:59", 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                                clockMode == 1 ? 0.f : draw::TextWidth(L"2026-12-31", clockMode == 2 ? 12.5f : 10.5f, DWRITE_FONT_WEIGHT_NORMAL));
        clockWidth -= std::clamp(clockWidth - (widest + 8), 0.f, 15.f);
    }
    if(style::companionBar)clockWidth=companion_clock::DateWidth();
    inputWidth = duoStatus || !showInputLanguage ? 0.f : custom::InputSlot();
    stripWidth = desktopStrip ? 12.f : 0.f;
    lead = mediaInside > 0 && appsLeft ? mediaInside + 10 : 0.f;
    statusWidth = (duoStatus ? 172.f : std::min(252.f, std::max(226.f, screenWidth * .25f)) + powerWidth - 58) - (94 - clockWidth) +
                  ExtrasWidth(extras.size()) + inputWidth + stripWidth + lead + (duoStatus ? 0.f : 10.f);
    float pinned = pinnedTray.Layout(kQuickX + lead, std::max(24.f, std::min(288.f, screenWidth - statusWidth - 280)), false);
    statusWidth += pinned;
    updateWidth = winupdate::RestartPending() ? 24.f : 0.f;
    statusWidth += updateWidth;
    updateX = kQuickX + lead + pinned;
    quickX = updateX + updateWidth;
    clockX = statusWidth - kStatusInset - clockWidth - stripWidth;
    extrasX = clockX - ExtrasWidth(extras.size());
    powerX = extrasX - powerWidth;
    inputX = powerX - inputWidth - (duoStatus ? 0.f : 10.f);
}

void Dock::PlaceStartPiece(MONITORINFO& info, float& scale, float& statusX, float& x, int& height, const bool& atTop,
    int& top, auto& px) {
    int startSize = int(kStartSize * scale + .5f);
    pillTop = top;
    startTop = top + int(2 * scale + .5f);
    if (edge) {
        int strip = std::max(2, int(2 * scale / style::DockZoom() + .5f));
        SetWindowPos(edge, HWND_TOPMOST, info.rcMonitor.left, atTop ? info.rcMonitor.top : info.rcMonitor.bottom - strip, info.rcMonitor.right - info.rcMonitor.left, strip,
                     SWP_NOACTIVATE | (away && !concealedFull && !concealedTray ? SWP_SHOWWINDOW : 0));
    }
    const RECT row{px(x), top, px(x) + int(appsWidth * scale + .5f), top + height};
    const RECT button{px(x - startGap - kStartSize), top + int(2 * scale + .5f), px(x - startGap - kStartSize) + startSize, top + int(2 * scale + .5f) + startSize};
    RECT targetStatus{px(statusX), top, px(statusX) + int(statusWidth * scale + .5f), top + height};
    const bool laneChanged = !EqualRect(&targetStatus, &lowerTarget) || !EqualRect(&row, &rowMotion.apps);
    if (laneChanged) {
        GetWindowRect(apps.Handle(), &lowerStartRow);
        lowerTarget = targetStatus;
        lowerMoving = true;
    }
    MoveRow(row, button, false);
    // Move the strip BEFORE a newly widened status surface can cover its old physical pixels.
    if (laneChanged && lowerLaneChanged) lowerLaneChanged();
    status.Place(targetStatus.left, top, targetStatus.right - targetStatus.left, height);
    if (laneChanged && !FrameClock::Instance().Running(&rowKey)) lowerMoving = false;
    if (laneChanged && lowerLaneChanged) lowerLaneChanged();
    start.SetGlassShape(D2D1::RectF(0, 0, kStartSize, kStartSize), kStartSize / 2);
    status.SetGlassShape(D2D1::RectF(0, 0, statusWidth, kHeight), kRadius);
    start.SetInputArea(D2D1::RectF(0, 0, kStartSize, kStartSize));
    status.SetInputArea(D2D1::RectF(0, 0, statusWidth, kHeight));
    DrawStart();
    DrawStatus();
    if (presence < 1) ApplyPresence();
}

void Dock::MeasureStatusLimit(float& statusLimit) {
    // Both app overflow and centring use this limit. Give configured widgets a usable
    // first slot plus the paging key, without borrowing the minimum app/overflow row.
    const float minimum = MinimumApps(statusLimit) + appFirst + kItem + kTrailing + 12;
    const float reservation = (lowerWidgetDips + 24.f) / style::DockZoom();
    statusLimit -= std::clamp(statusLimit - minimum, 0.f, reservation);
}

void Dock::PositionDockBand(HMONITOR& monitor, MONITORINFO& info, float& scale, int& height, const bool& atTop, int& inset) {
    int band = behindDock || autoHide ? 0 : height + int(spacing * 2 * scale);
    // The top bar's own appbar already holds its band; the island has none.
    if (band && atTop && inset && !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["TopStatusBar"].Bool(false)) band += inset;
    // Another edge or monitor: the old band goes first.
    UINT side = atTop ? ABE_TOP : ABE_BOTTOM;
    if (appbar && (side != reservedSide || monitor != reservedMonitor)) Reserve(0);
    reservedSide = side;
    reservedMonitor = monitor;
    if (NeedsReservation(band, info.rcMonitor)) Reserve(band);
}

bool Dock::PlaceSearchPiece(MONITORINFO& info) {
    desktopsX = searchButton ? kSearchX + kSearchWidth : kSearchX;
    appFirst = kSearchX + (searchButton ? kSearchWidth : 0) + (desktopsButton ? kSearchWidth : 0);
    pitch = style::DexLowerBar() ? dex::Pitch : kItem;
    groupGap = style::DexLowerBar() ? dex::GroupGap : kGroupGap;
    if (style::dexStyle) {
        LayoutDex(info);
        return true;
    }
    if (presence >= 1 && !concealedFull && !concealedTray && apps.Visible()) ShowSides();
    if (style::DockVertical()) {
        LayoutSide(info);
        return true;
    }
    return false;
}

void Dock::ScaleDockPieces(MONITORINFO& info, float& scale, float& statusX, float& x, int& top) {
    float startBefore = startDip, topBefore = topDip;
    startDip = (x - startGap - kStartSize) * style::DockZoom();
    float statusNow = statusX * style::DockZoom(), appsNow = (x + appsWidth) * style::DockZoom();
    bool moved = statusNow != statusDip || appsNow != appsRightDip;
    statusDip = statusNow;
    appsRightDip = appsNow;
    // With the media capsule inside, every layout re-places it: the status window may have been put over it.
    if ((moved || lead > 0) && statusMoved) statusMoved();
    topDip = float(top - info.rcMonitor.top) / (scale / style::DockZoom());
    // also when the apps pill or the status pill changed size (apps at the left keep the start button where
    // it is, so an app closing gave the Now Bar more room without telling it).
    if (laidOut && (startBefore != startDip || topBefore != topDip || moved)) laidOut();
}

void Dock::ReserveMediaSpace(float& screenWidth, float& statusLimit) {
    if (displayStatus && lowerWidgetDips > 0 && (!style::companionBar || appsLeft || style::DockAtTop())) {
        MeasureStatusLimit(statusLimit);
    }
    if (style::DockBottomLeft() && mediaSpace > 0) statusLimit = std::min(statusLimit, (screenWidth - mediaSpace) / 2);
    SplitOverflow(statusLimit);
    appsWidth = appFirst + RowWidth(items.size()) + (hidden.empty() ? 0 : kItem) + kTrailing;
}

bool Dock::ResolveDockMonitor(MONITORINFO& info) {
    if(style::companionBar){
        LayoutCompanionTopStatus(info);
        LayoutDex(info);
        return true;
    }
    return false;
}

void Dock::Layout() {
    if(!style::companionBar&&statusFaceOwner){statusFaceOwner=nullptr;companionStatusPanel={};status.SetPresentation(1,true);}
    if (!style::companionBar && companionStatusScene) SetCompanionStatusScene(1, true);
    status.SetSmoothViewport(style::companionBar);
    HMONITOR monitor = Monitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    // DockSizing: the whole dock is drawn at the chosen size.
    for (Surface* piece : {&start, &apps, &status}) {
        piece->SetZoom(style::DockZoom());
        piece->UseMonitorDpi(monitor);
        dock_look::ConfigureBackdrop(*piece);
    }
    float scale = apps.Scale();
    if (PlaceSearchPiece(info)) return;
    float screenWidth = float(info.rcMonitor.right - info.rcMonitor.left) / scale;
    MeasureStatusClock(screenWidth);
    if (ResolveDockMonitor(info)) return;
    float statusX = screenWidth - statusWidth - edgeGap;
    float statusLimit = displayStatus ? statusX : screenWidth;
    ReserveMediaSpace(screenWidth, statusLimit);
    // DockLayout.Compute: the apps pill is centred on the screen, kept clear of the status pill.
    float x = std::max(MinimumApps(statusLimit), std::min((screenWidth - appsWidth) / 2, statusLimit - appsWidth - 12));
    if (appsLeft || style::DockBottomLeft()) x = edgeGap + kStartSize + startGap;
    int height = int(kHeight * scale + .5f);
    const bool atTop = style::DockAtTop();
    int bottom = replace ? info.rcMonitor.bottom - int(spacing * scale) : info.rcWork.bottom - int(spacing * scale);
    style::dockLift = replace ? 0.f : float(atTop ? info.rcWork.top - info.rcMonitor.top : info.rcMonitor.bottom - info.rcWork.bottom) / (scale / style::DockZoom());
    int top = bottom - height;
    // Under the top bar or the island (their band is `dockInset` unzoomed DIPs).
    int inset = int(style::dockInset * scale / style::DockZoom() + .5f);
    if (atTop) top = (replace ? info.rcMonitor.top : info.rcWork.top) + inset + int(spacing * scale);
    ScaleDockPieces(info, scale, statusX, x, top);
    auto px = [&](float dip) { return info.rcMonitor.left + int(dip * scale + .5f); };
    if (replace) {
        PositionDockBand(monitor, info, scale, height, atTop, inset);
    }
    PlaceStartPiece(info, scale, statusX, x, height, atTop, top, px);
}

bool Dock::SearchContains(POINT screen) const {
    const RECT button = SearchBounds();
    return PtInRect(&button, screen);
}

RECT Dock::SearchBounds() const {
    if (Origin() != this) {
        return Origin()->SearchBounds();
    }
    RECT box{};
    if (style::companionBar || !(searchButton || style::DexLowerBar()) || !apps.Visible() || !GetWindowRect(apps.Handle(), &box)) {
        return {};
    }
    float scale = apps.Scale();
    RECT button = AppColumn(kSearchX, kSearchWidth);
    if (style::DexLowerBar()) {
        D2D1_RECT_F pill = DexSlot(kSearchSlot);
        button.left = box.left + LONG(pill.left * scale);
        button.right = box.left + LONG(pill.right * scale);
    }
    return button;
}

bool Dock::StatusContains(POINT screen) const {
    if (Origin() != this) return Origin()->StatusContains(screen);
    if(style::companionBar)return CompanionStatusHit(screen);
    RECT box;
    return displayStatus && status.Visible() && GetWindowRect(status.Handle(), &box) && PtInRect(&box, screen);
}

bool Dock::PlanBud(DockPart part, const void* holder, Bud& bud) {
    if (Origin() != this) return Origin()->PlanBud(part, holder, bud);
    if (style::dexStyle || (style::companionBar && (part==DockPart::Start || part==DockPart::Search))) return false;
    if ((concealedFull && !fullRevealed) || concealedTray || part == DockPart::None || (part == DockPart::Search && !searchButton)) return false;
    Surface& piece = part == DockPart::Start ? start : part == DockPart::Search ? apps : status;
    if (!piece.Visible()) return false;
    RECT box;
    GetWindowRect(piece.Handle(), &box);
    float scale = piece.Scale();
    auto column = [&](float x, float width, float pad) {
        if (style::DockVertical())
            return RECT{box.left, box.top + LONG((x - pad) * scale + .5f), box.right, box.top + LONG((x + width + pad) * scale + .5f)};
        return RECT{box.left + LONG((x - pad) * scale + .5f), box.top, box.left + LONG((x + width + pad) * scale + .5f), box.bottom};
    };
    // C# PlanPiece: a part of the status capsule is as tall as the capsule, 4 wider on each side.
    if (part == DockPart::Start) bud.source = box;
    else if (part == DockPart::Search) bud.source = column(kSearchX, kSearchWidth, 0);
    else if (part == DockPart::Quick) bud.source = column(quickX, inputX - quickX, 4);
    else bud.source = column(clockX, clockWidth, 4);
    planned = holder;
    bud.carried = takenBy && takenBy != holder && taken == part && takenK > .5f;
    bud.take = [this, part, holder](float k) { Take(part, k, holder); };
    bud.release = [this, holder] { ReleaseTaken(holder); };
    return true;
}

// The duo gauge centred on `centre`.
void Dock::DrawDuo(ID2D1DeviceContext* context, float centre) {
    DuoState state;
    bool connected = false;
    state.level = ReadBattery(connected);
    state.powered = connected;
    state.low = state.level >= 0 && state.level <= 20 && !connected;
    state.ink = Ink();
    state.darkDock = !darkInk[2];
    if (network.present) {
        state.network = network.connected ? "wifi" : "wifi-disconnected";
        int signal = network.quality;
        state.mark.bars = signal < 0 ? 3 : signal >= 75 ? 3 : signal >= 40 ? 2 : signal > 0 ? 1 : 0;
        state.mark.generation = network.generation;
        state.mark.traffic = traffic;
        state.networkAlpha = network.connected ? 1.f : .55f;
    }
    state.dots = muted || volume <= 0 ? 0 : std::min(4, (int(volume) + 24) / 25);
    DrawDuoStatus(context, D2D1::Point2F(centre - 16, kHeight / 2 - 17), state, duoPhase);
}

void Dock::PlayCharge() {
    // Custom Motion.ChargeEnabled: the charge animation has its own switch, so it ignores "부드러운 전환" and only follows
    // Windows' own animation effects.
    BOOL windowsAnimations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &windowsAnimations, 0);
    if (!chargeAnimation || !windowsAnimations || style::dexStyle || !status.Visible())
        return;
    if (duoStatus) {
        duoPhase = 0;
        duoElapsed = 0;
        FrameClock::Instance().Run(&duoPhase, [this](double seconds) {
            duoElapsed += seconds;
            duoPhase = DuoPulse(duoElapsed);
            DrawStatus();
            return duoPhase >= 0;
        });
        return;
    }
    charging = 0;
    ChargeAt(0, charge);
    FrameClock::Instance().Run(&charge, [this](double seconds) {
        if (charging < 0) return false;
        if (!status.Visible()) {
            charging = -1;
            return false;
        }
        charging += seconds;
        bool running = ChargeAt(charging, charge);
        if (!running) charging = -1;
        DrawStatus();
        return running;
    });
}

bool Dock::StartLeftRect(RECT& box) const {
    if (Origin() != this) return Origin()->StartLeftRect(box);
    if(style::DexLowerBar() && (appsLeft||style::dockAlignLeft) && apps.Visible()) {box=AppColumn(dexLeft+dexRow.start,std::min(34.f,dexRow.grid-dexRow.start));return true;}
    return appsLeft && !style::DexLowerBar() && start.Visible() && GetWindowRect(start.Handle(), &box);
}

bool Dock::SearchLeftRect(RECT& box) const {
    if (Origin() != this) return Origin()->SearchLeftRect(box);
    if(style::DexLowerBar()){if(!(appsLeft||style::dockAlignLeft))return false;box=SearchBounds();return !IsRectEmpty(&box);}
    if (!appsLeft) return false;
    if (searchButton && apps.Visible()) {
        box = AppColumn(kSearchX, kSearchWidth);
        return box.right > box.left;
    }
    return StartLeftRect(box);
}

bool Dock::BarRect(RECT& box) const {
    return (!concealedFull || fullRevealed) && !concealedTray && status.Visible() && GetWindowRect(status.Handle(), &box);
}

void Dock::Take(DockPart part, float k, const void* holder) {
    // A panel still folding away must not take the dock back from the one that is opening.
    if (holder != planned) return;
    k = std::clamp(k, 0.f, 1.f);
    if (taken != DockPart::None && taken != part) ReleaseTaken(takenBy);
    // Whole pixels of the cut: redrawn only when something visibly moved.
    bool moved = taken != part || std::abs(takenK - k) * 100 >= .5f || (k >= 1 && takenK < 1) || (k <= 0 && takenK > 0);
    taken = part;
    takenBy = holder;
    if (!moved) return;
    takenK = k;
    if (part == DockPart::Start) {
        // the start button stays while Start is open (the panel still unfolds from it).
    } else if (part == DockPart::Search) {
        // the search button stays too.
    } else {
        // the quick settings column and the clock stay where they are while their panel is open.
    }
}

void Dock::ReleaseTaken(const void* holder) {
    if (taken == DockPart::None || takenBy != holder) return;
    DockPart was = taken;
    taken = DockPart::None;
    takenBy = nullptr;
    takenK = 0;
    if (was == DockPart::Start) {
        // it never went (Take).
    } else if (was == DockPart::Search) {
        DrawApps();
    } else {
        status.SetGlassShape(style::DockVertical() ? D2D1::RectF(0, 0, kHeight, statusWidth) : D2D1::RectF(0, 0, statusWidth, kHeight), kRadius);
        DrawStatus();
    }
}

bool Dock::StartContains(POINT screen) const {
    if (Origin() != this) return Origin()->StartContains(screen);
    RECT box;
    if (style::DexLowerBar()) {
        // The start and app list keys are the bar's own toggles, not presses outside their panels.
        if (!GetWindowRect(apps.Handle(), &box)) return false;
        float scale = apps.Scale();
        RECT keys{box.left + LONG(DexSlot(kDexStartSlot).left * scale), box.top, box.left + LONG(DexSlot(kDexAppsSlot).right * scale), box.bottom};
        return PtInRect(&keys, screen);
    }
    return GetWindowRect(start.Handle(), &box) && PtInRect(&box, screen);
}

void Dock::DrawStart() {
    if (!displayApps) return;
    start.Draw([&](ID2D1DeviceContext* context) {
        inkDark = darkInk[0];
        Plate(context, D2D1::RectF(0, 0, kStartSize, kStartSize));
        // The C# start piece: Glyph "apps" (3x3 dots) at 23; the whole button grows to 1.09 under the pointer and the
        // glyph has its own Motion.Dock press (the glass itself does not scale here: WPF scaled only the button's content).
        float grow = startGrow.value * startPress.cell.scale.value;
        float size = 23 * grow * startPress.Scale();
        D2D1_COLOR_F ink = Ink(startPress.cell.opacity.value);
        if (systemStart) ink = D2D1::ColorF(colour::kStartBlue, startPress.cell.opacity.value);
        // Custom StartIconWindows: the Windows logo in the dock's opposite ink (the same start screen opens).
        else if (startLogo) ink = style::DockDark() ? D2D1::ColorF(colour::kWhite, startPress.cell.opacity.value) : D2D1::ColorF(colour::kDeepInk, startPress.cell.opacity.value);
        glyphs::Draw(context, systemStart || startLogo ? "windows-start" : "apps", ink, D2D1::Point2F(kStartSize / 2, kStartSize / 2 + startPress.lift * grow), size);
        DrawStop(context, start.Handle());
    });
}

float Dock::ItemX(size_t index) const {
    bool unpinned = index < items.size() && !items[index].pinned;
    return appFirst + RowWidth(index) + (unpinned ? groupGap : 0);
}

std::wstring Dock::PressKey(int index) const {
    if (index == kSearchSlot) return L"#search";
    if (index == kDesktopsSlot) return L"#desktops";
    if (index == kDexStartSlot) return L"#start";
    if (index == kDexAppsSlot) return L"#apps";
    if (index == kDexShowSlot) return L"#show";
    if (index == kDexBackSlot) return L"#back";
    if (index == kMoreSlot) return L"#more";
    if (index < 0 || index >= int(items.size())) return {};
    std::wstring key = Lower(items[index].pin.key);
    if (items[index].further) key += L"|" + std::to_wstring(reinterpret_cast<ULONG_PTR>(items[index].windows.front()));
    return key;
}

const DockPress* Dock::PressOf(int index) const {
    auto found = presses.find(PressKey(index));
    return found == presses.end() ? nullptr : &found->second;
}

void Dock::AnimateApps() {
    FrameClock::Instance().Run(&apps, [this](double seconds) {
        std::wstring hovered = PressKey(hover);
        bool moving = false;
        for (auto it = presses.begin(); it != presses.end();) {
            it->second.Step(seconds, hoverGrow && !hovered.empty() && it->first == hovered);
            moving = moving || it->second.Moving();
            // A settled button at rest needs no state.
            if (it->second.AtRest()) it = presses.erase(it);
            else ++it;
        }
        DrawApps();
        return moving;
    });
}

void Dock::AnimateStart() {
    FrameClock::Instance().Run(&start, [this](double seconds) {
        startPress.Step(seconds, hoverGrow && startHover);
        startGrow.Step(seconds);
        DrawStart();
        return startPress.Moving() || startGrow.Moving();
    });
}

void Dock::AnimateStatus() {
    FrameClock::Instance().Run(&status, [this](double seconds) {
        bool moving = false;
        for (auto& press : statusPress) {
            press.Step(seconds);
            moving = moving || press.Moving();
        }
        DrawStatus();
        return moving;
    });
}

Dock::AppSignal Dock::ReadAppSignal(const Item& item) const {
    if (item.further) return {0, false, -1, false, LabelOf(item)};
    int count = 0;
    for (HWND window : item.windows) {
        wchar_t title[64] = L"";
        GetWindowTextW(window, title, 64);
        if (title[0] != L'(' && title[0] != L'[') continue;
        int number = _wtoi(title + 1);
        const wchar_t* end = title + 1;
        while (iswdigit(*end)) ++end;
        if (number > 0 && (*end == L')' || *end == L']')) count = std::max(count, number);
    }
    const std::wstring program = ProgramOf(item);
    return {count, !item.pin.appId.empty() && custom::AppAlert(item.pin.appId), custom::AppProgress(program), otb_mute_is(program.data(), program.size()), LabelOf(item)};
}

bool Dock::AppSignalsChanged() const {
    if (paintedAppSignals.size() != items.size()) return true;
    for (size_t i = 0; i < items.size(); ++i)
        if (!(paintedAppSignals[i] == ReadAppSignal(items[i]))) return true;
    return false;
}

// The bar under a busy app runs to the other end and back.
static float RunnerPhase() {
    constexpr double kRound = 1200, kTurn = 6.283185307179586;
    return float(.5 - .5 * std::cos(std::fmod(FrameClock::Milliseconds(), kRound) / kRound * kTurn));
}

constexpr float kAttentionReach = .78f, kAttentionSwell = .12f;  // of the icon's width
static void DrawAttention(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float fade) {
    float phase = float(GetTickCount64() % 1800) / 1800.f;
    float pulse = .5f + .5f * std::sin(phase * 6.2831853f);
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour::kRed, (.55f + .35f * pulse) * fade)}, {.6f, D2D1::ColorF(colour::kRed, (.25f + .2f * pulse) * fade)},
                                  {1.f, D2D1::ColorF(colour::kRed, 0)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> glow;
    collection = gradient::Stops(context, stops, 3);
    D2D1_POINT_2F middlePoint = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    float reach = (box.right - box.left) * (kAttentionReach + kAttentionSwell * pulse);
    if (collection)
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(middlePoint, D2D1::Point2F(0, 0), reach, reach), collection.Get(), glow.Put());
    if (glow) context->FillEllipse(D2D1::Ellipse(middlePoint, reach, reach), glow.Get());
}

void Dock::DrawPinnedItem(float& scale, ID2D1DeviceContext*& context, auto& brush, auto& item, float& fade,
    D2D1_RECT_F& box) {
    if (PlaceOf(item.pin) == Place::Folder || (PlaceOf(item.pin) == Place::Group && groups::IsFolder(item.pin.target)))
        return DrawFolderIcon(context, item, box, fade);
    if (PlaceOf(item.pin) == Place::Group) return DrawGroupIcon(context, item, box, fade);
    // a window of it asks for attention — a red glow behind it, slowly rising and falling.
    bool attention = std::any_of(item.windows.begin(), item.windows.end(), [this](HWND window) { return flashing.count(window) > 0; });
    if (attention) DrawAttention(context, box, fade);
    const int iconPixels = int(kIcon * kHoverScale * scale + .5f);
    const bool isWeb = webapp::IsWebApp(item.pin.appId, item.pin.target, item.pin.executable);
    std::wstring primarySource = DockIconSource(item.pin);
    ID2D1Bitmap* iconBitmap = nullptr;
    // For a running browser PWA without a dedicated shortcut icon, prefer the live window icon over the browser executable.
    if (isWeb && !item.windows.empty() && webapp::IsBrowserExecutable(primarySource)) {
        wchar_t handle[32];
        swprintf(handle, 32, L"window:%llx", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(item.windows.front())));
        iconBitmap = Icons::Get(context, handle, iconPixels, item.pin.Identity() + L"|window", true, apps.Handle());
    }
    if (!iconBitmap) {
        iconBitmap = Icons::Get(context, primarySource, iconPixels, DockIconIdentity(item.pin), true, apps.Handle());
    }
    // Updated Electron/Squirrel or non-AppsFolder executables: try resolved executable path next (never fall back to host browser exe for a PWA).
    if (!iconBitmap && !isWeb && !item.pin.executable.empty() && primarySource != item.pin.executable)
        iconBitmap = Icons::Get(context, item.pin.executable, iconPixels, item.pin.Identity() + L"|exe", true, apps.Handle());
    // Web apps or apps with dynamic window icons (Electron/PWA/custom WM_SETICON): fall back to the live window icon.
    if (!iconBitmap && !item.windows.empty()) {
        wchar_t handle[32];
        swprintf(handle, 32, L"window:%llx", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(item.windows.front())));
        iconBitmap = Icons::Get(context, handle, iconPixels, item.pin.Identity() + L"|window", true, apps.Handle());
    }
    // Final fallback for closed PWA if AppsFolder/shortcut failed: executable icon.
    if (!iconBitmap && isWeb && !item.pin.executable.empty() && primarySource != item.pin.executable)
        iconBitmap = Icons::Get(context, item.pin.executable, iconPixels, item.pin.Identity() + L"|exe", true, apps.Handle());
    if (!iconBitmap) iconBitmap = Icons::Stock(context);
    if (iconBitmap) {
        context->DrawBitmap(iconBitmap, box, fade, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    } else {
        brush->SetColor(Ink(.3f * fade));
        if (auto blank = Squircle(box, 9)) context->FillGeometry(blank.Get(), brush.Get());
        brush->SetColor(Ink());
    }
}

void Dock::DrawLauncherButtons(ID2D1DeviceContext*& context, const bool& dex, auto& brush) {
    // Search: Glyph "dock-search" 22 in a 42x42 button at (10, 1).
    const DockPress* search = PressOf(kSearchSlot);
    float searchCell = search ? search->cell.scale.value : 1.f;
    if (!dex && searchButton)
        glyphs::Draw(context, "dock-search", Ink(search ? search->cell.opacity.value : 1.f),
                 AppPoint(kSearchX + kSearchWidth / 2, kHeight / 2 + (search ? search->lift : 0) * searchCell),
                 22 * searchCell * (search ? search->Scale() : 1.f));
    if (!dex && desktopsButton) {
        const DockPress* views = PressOf(kDesktopsSlot);
        float cell = views ? views->cell.scale.value : 1.f;
        glyphs::Draw(context, "dock-desktops", Ink(views ? views->cell.opacity.value : 1.f),
                     AppPoint(desktopsX + kSearchWidth / 2, kHeight / 2 + (views ? views->lift : 0) * cell),
                     22 * cell * (views ? views->Scale() : 1.f));
    }
    size_t pinned = 0;
    for (const auto& item : items) pinned += item.pinned ? 1 : 0;
    if (!dragKey.empty()) {
        auto order = Arranged(preview);
        pinned = 0;
        for (const auto& entry : order) pinned += entry.second ? 1 : 0;
    }
    if (pinned > 0 && pinned < items.size()) {
        float before = RowWidth(pinned);
        if (!dragKey.empty()) {
            const auto order = Arranged(preview);
            before = 0;
            for (size_t i = 0; i < items.size(); ++i)
                for (const auto& entry : order)
                    if (entry.second && _wcsicmp(entry.first.c_str(), items[i].pin.key.c_str()) == 0) before += ItemWidth(i);
        }
        float divider = appFirst + before + (dex ? 10 : kDividerGap);
        context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(divider, 10, divider + 1, 34)), .5f, .5f), brush.Get());
    }
}

void Dock::DrawAppIndicator(const ULONGLONG& now, bool& animateLoading, ID2D1DeviceContext*& context, const bool& dex,
    auto& brush, size_t& index, auto& item, float& centre, float& cell, float& fade) {
    // a download or copy of it in progress (the Now Bar's) as a thin bar under it.
    double progress = paintedAppSignals[index].progress;
    if (progress >= 0) {
        float dotY = 22 + 17 * cell, half = 1.5f * cell, wide = 26 * cell;
        D2D1_RECT_F track = AppRect(D2D1::RectF(centre - wide / 2, dotY - half, centre + wide / 2, dotY + half));
        brush->SetColor(Ink(.25f * fade));
        context->FillRoundedRectangle(D2D1::RoundedRect(track, half, half), brush.Get());
        D2D1_RECT_F done = track;
        done.right = done.left + (track.right - track.left) * float(progress);
        brush->SetColor(D2D1::ColorF(colour::kGreen, fade));
        if (done.right > done.left + .5f) context->FillRoundedRectangle(D2D1::RoundedRect(done, half, half), brush.Get());
        brush->SetColor(Ink());
    } else if (launching.count(item.pin.key) || progress == -2) {
        // An accepted launch without a window, or a confirmed indeterminate activity.
        // AppRect maps both endpoints for side docks; reduced motion keeps a still marker.
        bool moving = style::Animations();
        animateLoading |= moving;
        float cy = (dex ? 21.f : 22.f) + (dex ? 16.f : 17.f) * cell;
        float half = 1.55f * cell, lo = centre - 10 * cell, hi = centre + 10 * cell;
        brush->SetColor(Ink(.16f * fade));
        context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(lo, cy-half, hi, cy+half)), half, half), brush.Get());
        const float phase = moving ? RunnerPhase() : .5f;
        // The running part is a picture of its own (SyncRunners) unless the cell is being pressed or dragged.
        if (moving && cell == 1 && fade == 1) {
            brush->SetColor(Ink());
            return;
        }
        const float startX = lo + (hi - lo - 8 * cell) * phase;
        brush->SetColor(D2D1::ColorF(colour::kFocusBlue, fade));
        context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(startX, cy-half, startX+8*cell, cy+half)), half, half), brush.Get());
        brush->SetColor(Ink());
    } else if (runningDots && !item.windows.empty()) {
        bool front = std::find(item.windows.begin(), item.windows.end(), foreground) != item.windows.end();
        // One mark for each window, three at most; the app in front has a long first one.
        const int marks = std::min(int(item.windows.size()), 3);
        const float leading = (front ? marks > 1 ? 9.f : 12.f : 4.f) * cell, gap = 2.5f * cell;
        const float width = leading + float(marks - 1) * (4 * cell + gap), dotY = (dex ? 21.f : 22.f) + (dex ? 16.f : 17.f) * cell, half = 2 * cell;
        brush->SetColor(Ink((front ? 1.f : .55f) * fade));
        float from = centre - width / 2;
        for (int mark = 0; mark < marks; ++mark) {
            const float to = from + (mark ? 4 * cell : leading);
            D2D1_ROUNDED_RECT dot{AppRect(D2D1::RectF(from, dotY - half, to, dotY + half)), half, half};
            context->FillRoundedRectangle(dot, brush.Get());
            from = to + gap;
        }
        brush->SetColor(Ink());
    }
}

void Dock::DrawAppBadge(ID2D1DeviceContext*& context, auto& brush, size_t& index, float& fade, D2D1_RECT_F& box,
    int& count, bool& front, const std::wstring& key) {
    int seenBefore = badgeSeen.count(key) ? badgeSeen[key] : -1;
    if (count <= 0) badgeSeen.erase(key);
    else if (front) badgeSeen[key] = count;
    int seenAfter = badgeSeen.count(key) ? badgeSeen[key] : -1;
    if (seenBefore != seenAfter) {
        std::vector<std::wstring> lines;
        for (const auto& entry : badgeSeen) lines.push_back(std::to_wstring(entry.second) + L"\t" + entry.first);
        custom::SaveLines(L"badge-seen.txt", lines);
    }
    auto seenCount = badgeSeen.find(key);
    bool fresh = count > 0 && (seenCount == badgeSeen.end() || count > seenCount->second);
    bool alert = paintedAppSignals[index].alert;
    if (!alert) alertSeen.erase(key);
    else if (front) alertSeen.insert(key);
    bool dot = alert && !alertSeen.count(key) && !fresh;
    if (fresh) {
        std::wstring text = count > 99 ? L"99+" : std::to_wstring(count);
        float wide = text.size() > 1 ? 9.f + 5.f * float(text.size() - 1) : 8.f;
        D2D1_RECT_F badge = D2D1::RectF(box.right - wide + 2, box.top - 3, box.right + wide - 6 + 2, box.top + 11);
        badge.right = std::max(badge.right, badge.left + 14);
        brush->SetColor(D2D1::ColorF(colour::kRed, fade));
        context->FillRoundedRectangle(D2D1::RoundedRect(badge, 7, 7), brush.Get());
        draw::Label(context, text, 9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, badge, D2D1::ColorF(colour::kWhite, fade), false);
        brush->SetColor(Ink());
    } else if (dot) {
        D2D1_POINT_2F at = D2D1::Point2F(box.right - 1, box.top + 3);
        brush->SetColor(D2D1::ColorF(colour::kRed, fade));
        context->FillEllipse(D2D1::Ellipse(at, 6.5f, 6.5f), brush.Get());
        brush->SetColor(D2D1::ColorF(colour::kWhite, fade));
        context->FillEllipse(D2D1::Ellipse(at, 2.6f, 2.6f), brush.Get());
        brush->SetColor(Ink());
    }
}

// Its sound is off: a small mark at the lower corner, away from the badge.
void Dock::DrawMuteMark(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& box, float cell, float fade) const {
    const D2D1_POINT_2F at = D2D1::Point2F(box.right - 3.5f * cell, box.bottom - 5.5f * cell);
    const D2D1_COLOR_F ink = Ink();
    brush->SetColor(Ink(.94f * fade));
    context->FillEllipse(D2D1::Ellipse(at, 7.5f * cell, 7.5f * cell), brush);
    brush->SetColor(ink);
    glyphs::Draw(context, "mute", D2D1::ColorF(ink.r > .5f ? colour::kMuteInk : colour::kWhite, fade), at, 10 * cell);
}

void Dock::DrawAppMotion(const ULONGLONG& now, bool& animateLoading, float& scale, ID2D1DeviceContext*& context,
    const bool& dex, auto& brush, const float& iconSize) {
    for (size_t i = 0; i < items.size(); ++i) {
        // Drawn alone, a cell still has its neighbours' edges in its picture.
        if (partItem >= 0 && std::abs(int(i) - partItem) > 1) continue;
        const auto& item = items[i];
        // While an app is dragged the others slide to their new places and its own is dimmed to 28 %.
        float x = ItemX(i) + SlideOf(item.pin.key);
        float centre = x + pitch / 2;
        bool dragged = !dragKey.empty() && item.pin.key == dragKey;
        if (PlaceOf(item.pin) == Place::Divider) {
            const float middle = x + ItemWidth(i) / 2;
            brush->SetColor(Ink(dragged ? .28f : 1.f));
            context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(middle - .5f, 10, middle + .5f, 34)), .5f, .5f), brush.Get());
            brush->SetColor(Ink());
            continue;
        }
        // The icon grows from its centre under the pointer and bounces on a click (Motion.Dock).
        const DockPress* motion = PressOf(int(i));
        // The whole cell (icon and dot) also scales about its centre (x + 23, 22) and fades with Motion.Button.
        float cell = motion ? motion->cell.scale.value : 1.f, fade = (motion ? motion->cell.opacity.value : 1.f) * (dragged ? .28f : 1.f);
        float baseline = dex ? 21.f : 22.f;
        if (item.width > 0) DrawLabel(context, brush.Get(), item, x, fade, hover == int(i));
        float icon = iconSize * cell * (motion ? motion->Scale() : 1.f);
        float middle = baseline + ((dex ? 21.f : 20.f) + (motion ? motion->lift : 0) - baseline) * cell;
        D2D1_RECT_F box = AppRect(D2D1::RectF(centre - icon / 2, middle - icon / 2, centre + icon / 2, middle + icon / 2));
        const bool merging = preview.folder && item.pin.key == preview.target && !item.further;
        if (merging || dropOver == int(i)) {
            if (merging) {
                brush->SetColor(Ink(.75f));
                context->DrawRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(centre - 20, baseline - 19, centre + 20, baseline + 19)), 12, 12), brush.Get(), 2);
            }
            brush->SetColor(Ink(.18f));
            context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(centre - 21, baseline - 19, centre + 21, baseline + 19)), 13, 13), brush.Get());
            brush->SetColor(Ink());
        }
        DrawPinnedItem(scale, context, brush, item, fade, box);
        if (item.further) {
            DrawAppIndicator(now, animateLoading, context, dex, brush, i, item, centre, cell, fade);
            continue;
        }
        // a count in its window title ("(3) ...") as a red badge at the icon's corner.
        {
            int count = paintedAppSignals[i].titleCount;
            // seen once its window is in front — hidden until the count grows again (or goes and comes
            // back); the badge Windows' own taskbar button carries (Discord's unread dot) as a red dot with a
            // white one inside, seen the same way.
            bool front = std::find(item.windows.begin(), item.windows.end(), foreground) != item.windows.end();
            const std::wstring& key = item.pin.key;
            if (!badgeLoaded) {
                badgeLoaded = true;
                for (const auto& line : custom::LoadLines(L"badge-seen.txt")) {
                    size_t tab = line.find(L'\t');
                    if (tab != std::wstring::npos) badgeSeen[line.substr(tab + 1)] = _wtoi(line.substr(0, tab).c_str());
                }
            }
            DrawAppBadge(context, brush, i, fade, box, count, front, key);
        }
        if (paintedAppSignals[i].muted && !item.windows.empty()) DrawMuteMark(context, brush.Get(), box, cell, fade);
        DrawAppIndicator(now, animateLoading, context, dex, brush, i, item, centre, cell, fade);
    }
}

void Dock::DrawDexOverflow(const ULONGLONG& now, bool& animateLoading, float& scale, ID2D1DeviceContext*& context) {
    inkDark = darkInk[1];
    const bool dex = style::DexLowerBar();
    if (dex) DrawDexBar(context);
    else Plate(context, AppRect(D2D1::RectF(0, 0, rowExtent > 0 ? rowExtent : appsWidth, kHeight)));
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Ink(), brush.Put());
    DrawLauncherButtons(context, dex, brush);
    DrawGap(context, brush.Get());
    DrawStop(context, apps.Handle());
    // The Dex bar is 2 shorter and its icons are 27.
    const float iconSize = dex ? 28.f : kIcon;
    D2D1_MATRIX_3X2_F unshifted;
    context->GetTransform(&unshifted);
    if (dex) context->SetTransform(D2D1::Matrix3x2F::Translation(0, -1) * unshifted);
    DrawAppMotion(now, animateLoading, scale, context, dex, brush, iconSize);
    context->SetTransform(unshifted);
    // The "more" key: three dots (Glyph "more" 23), grown and faded as the app buttons.
    if (!hidden.empty()) {
        const DockPress* more = PressOf(kMoreSlot);
        float size = 23 / 24.f * (more ? more->cell.scale.value * more->Scale() : 1.f);
        brush->SetColor(Ink(more ? more->cell.opacity.value : 1.f));
        for (int dot = -1; dot <= 1; ++dot)
            context->FillEllipse(D2D1::Ellipse(AppPoint(moreX + pitch / 2 + dot * 7 * size, (dex?dex::Bar:kHeight) / 2), 1.5f * size, 1.5f * size), brush.Get());
    }
}

bool Dock::Runs(size_t index) const {
    return paintedAppSignals[index].progress < 0 && (paintedAppSignals[index].progress == -2 || launching.count(items[index].pin.key));
}

// The running part's place in the window (DIPs), as DrawAppIndicator draws it in a cell at rest.
D2D1_RECT_F Dock::RunnerAt(size_t index) const {
    const bool dex = style::DexLowerBar();
    const float centre = ItemX(index) + SlideOf(items[index].pin.key) + pitch / 2, cy = (dex ? 21.f : 22.f) + (dex ? 16.f : 17.f), half = 1.55f;
    const float phase = RunnerPhase(), startX = centre - 10 + 12 * phase;
    auto box = AppRect(D2D1::RectF(startX, cy - half, startX + 8, cy + half));
    if (dex) box.top -= 1, box.bottom -= 1;
    return box;
}

bool Dock::PlaceRunner(size_t index) {
    auto& runner = runners[items[index].pin.key];
    if (!runner) runner = std::make_unique<Runner>();
    const auto at = RunnerAt(index);
    const float scale = apps.Scale();
    const LONG left = LONG(std::floor(at.left * scale)), top = LONG(std::floor(at.top * scale));
    const bool upright = at.bottom - at.top > at.right - at.left;
    const int width = int(std::ceil((at.right - at.left) * scale)) + 2, height = int(std::ceil((at.bottom - at.top) * scale)) + 2;
    // Across its way it keeps its place between two pixels inside the picture; along it the compositor does.
    const float insetX = upright ? at.left - left / scale : 0, insetY = upright ? 0 : at.top - top / scale;
    const bool fresh = !runner->picture.Made();
    if (!runner->picture.Make(apps, width, height)) return false;
    if (fresh || runner->at.right - runner->at.left != at.right - at.left || (upright ? runner->at.left != at.left : runner->at.top != at.top)) {
        runner->picture.Draw([&](ID2D1DeviceContext* context) {
            Com<ID2D1SolidColorBrush> blue;
            context->CreateSolidColorBrush(D2D1::ColorF(colour::kFocusBlue), blue.Put());
            const auto body = D2D1::RectF(insetX, insetY, insetX + at.right - at.left, insetY + at.bottom - at.top);
            if (blue) context->FillRoundedRectangle(D2D1::RoundedRect(body, 1.55f, 1.55f), blue.Get());
        });
        runner->picture.Window({0, 0, apps.PixelWidth(), apps.PixelHeight()});
    }
    runner->at = at;
    runner->picture.Move(upright ? float(left) : at.left * scale, upright ? at.top * scale : float(top));
    runner->picture.Show();
    return true;
}

// After a drawing of the dock: a runner for each busy app at rest, none for the others.
void Dock::SyncRunners() {
    std::set<std::wstring> busy;
    if (style::Animations() && dragKey.empty() && paintedAppSignals.size() == items.size())
        for (size_t i = 0; i < items.size(); ++i) {
            const DockPress* motion = PressOf(int(i));
            if (!Runs(i) || (motion && (motion->cell.scale.value != 1 || motion->cell.opacity.value != 1))) continue;
            if (PlaceRunner(i)) busy.insert(items[i].pin.key);
        }
    std::erase_if(runners, [&](const auto& each) { return !busy.count(each.first); });
}

// The bar under an app that is starting or answering runs for minutes when an AI answers: only its picture is moved,
// once a frame. False when more than that has changed.
bool Dock::DrawLoadingParts() {
    const auto now = GetTickCount64();
    if (!displayApps || !dragKey.empty() || paintedAppSignals.size() != items.size()) return false;
    for (const auto& [key, launch] : launching)
        if (!launch.Active(now)) return false;
    bool any = false;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!Runs(i)) continue;
        any = true;
        const auto runner = runners.find(items[i].pin.key);
        if (!style::Animations() || runner == runners.end() || !PlaceRunner(i)) return false;
    }
    return any;
}

void Dock::DrawApps() {
    if (!displayApps) return;
    const auto now = GetTickCount64();
    for (auto i = launching.begin(); i != launching.end();) {
        if (!i->second.Active(now)) i = launching.erase(i);
        else ++i;
    }
    paintedAppSignals.clear();
    paintedAppSignals.reserve(items.size());
    for (const auto& item : items) paintedAppSignals.push_back(ReadAppSignal(item));
    bool animateLoading = false;
    float scale = apps.Scale();
    apps.Draw([&](ID2D1DeviceContext* context) {
        DrawDexOverflow(now, animateLoading, scale, context);
    });
    SyncRunners();
    animateLoading &= apps.Visible() && !concealedFull && !concealedTray && presence > 0.f;
    if (animateLoading != loadingTimer) {
        loadingTimer = animateLoading;
        if (loadingTimer) FrameClock::Instance().RunPassive(&loadingTimer, [this](double) { return RefreshVisibleApps(); });
        else FrameClock::Instance().Stop(&loadingTimer);
    }
}

void Dock::ReadWifi() {
    if (!displayStatus || style::dexStyle) {
        KillTimer(status.Handle(), kWifiTimer);
        return;
    }
    network = wifi->Read();
    // As the C# shell: an arrow is lit when its counter grew since the previous read.
    if (network.connected && network.sent >= 0 && network.received >= 0) {
        traffic = (lastSent >= 0 && network.sent > lastSent ? 1 : 0) | (lastReceived >= 0 && network.received > lastReceived ? 2 : 0);
        lastSent = network.sent;
        lastReceived = network.received;
    } else {
        traffic = -1;
        lastSent = lastReceived = -1;
    }
    // RuntimeCadence.Wifi: every 10 s on AC, 30 s on battery.
    SetTimer(status.Handle(), kWifiTimer, OnBattery() ? 30000 : 10000, nullptr);
}

void dock_look::ConfigureBackdrop(Surface& surface) {
    surface.SetDockGlass();
    surface.SetBackdropBlur(Blur());
    surface.SetBackdropHidden(!Blurred());
}

bool dock_look::AdaptiveInkEnabled() { return Mode() != Solid && Mode() != Picture; }

bool dock_look::DefaultDarkInk() {
    return Mode() != IconsOnly && (style::Fluid() ? style::Day() : !style::DockDark());
}

bool dock_look::SampleDarkInk(double sampled, bool known, bool dark) {
    if (sampled < 0) return dark;
    // Undo the dock tint estimate, then use a deadband to avoid flickering near the threshold.
    const double coverage = Mode() == IconsOnly ? 0 : .3;
    const double own = style::DockDark() ? .1 : .9;
    const double behind = std::clamp((sampled - coverage * own) / (1 - coverage), 0.0, 1.0);
    return behind >= (known ? (dark ? .50 : .60) : .55);
}

D2D1_COLOR_F dock_look::Ink(float dark, float alpha) {
    const auto ink = D2D1::ColorF(colour::kDarkInk, alpha);
    const float k = std::clamp(dark, 0.f, 1.f);
    if (k == 1.f) return ink;
    return D2D1::ColorF(1.f + (ink.r - 1.f) * k, 1.f + (ink.g - 1.f) * k, 1.f + (ink.b - 1.f) * k, alpha);
}

// LiquidReadability.Sample: the mean luminance of the area shrunk to 8x8 (HALFTONE StretchBlt from the screen).
// Uses a thread-local 32-bit DIBSection + Rust otb_mean_luminance_bgra instead of per-call GDI allocation & 64x GetPixel.
double dock_look::SampleLuminance(RECT area) {
    if (area.right - area.left < 4 || area.bottom - area.top < 2) return -1;
    // The sampling worker may exit immediately after this call. Own the DIB and DC
    // through Windows FLS so emulated TLS teardown cannot invalidate their owner.
    static ThreadLocal<LuminanceScratch> storage;
    return ScreenLuminance(area, 8, 8, storage.Get());
}

namespace {
struct Sampler {
    std::mutex gate;
    std::condition_variable wake;
    std::deque<std::function<void()>> queue;
    std::thread worker;
    bool stopping = false;
};

Sampler& SharedSampler() {
    static Sampler sampler;
    return sampler;
}

void RunSamplerLoop() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Sampler& sampler = SharedSampler();
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(sampler.gate);
            sampler.wake.wait(lock, [&] { return sampler.stopping || !sampler.queue.empty(); });
            if (sampler.stopping && sampler.queue.empty()) break;
            job = std::move(sampler.queue.front());
            sampler.queue.pop_front();
        }
        if (job) job();
    }
}
}  // namespace

void dock_look::RunSample(std::function<void()> work) {
    if (!work) return;
    Sampler& sampler = SharedSampler();
    {
        std::lock_guard<std::mutex> lock(sampler.gate);
        if (sampler.stopping) return;
        if (!sampler.worker.joinable()) sampler.worker = std::thread(RunSamplerLoop);
        if (sampler.queue.size() >= 16) sampler.queue.pop_front();
        sampler.queue.push_back(std::move(work));
    }
    sampler.wake.notify_one();
}

void dock_look::StopSampler() {
    Sampler& sampler = SharedSampler();
    {
        std::lock_guard<std::mutex> lock(sampler.gate);
        sampler.stopping = true;
        sampler.queue.clear();
    }
    sampler.wake.notify_all();
    if (sampler.worker.joinable()) sampler.worker.join();
    std::lock_guard<std::mutex> lock(sampler.gate);
    sampler.stopping = false;
}

void Dock::SampleInk() {
    // A solid or picture background keeps Glass95.DockForeground (DockAdaptiveInk is off).
    if (!dock_look::AdaptiveInkEnabled()) {
        KillTimer(status.Handle(), kInkTimer);
        return;
    }
    // DockAdaptiveInk.RefreshInk: every second on AC, two on battery, read off the interface thread.
    SetTimer(status.Handle(), kInkTimer, OnBattery() ? 2000 : 1000, nullptr);
    if (inkBusy || concealedFull || concealedTray || away || !otb_display_on()) return;
    std::array<RECT, 3> areas{};
    HWND windows[3] = {start.Handle(), apps.Handle(), status.Handle()};
    for (int i = 0; i < 3; ++i)
        if (!IsWindowVisible(windows[i]) || !GetWindowRect(windows[i], &areas[i])) areas[i] = RECT{};
    inkBusy = true;
    HWND target = status.Handle();
    dock_look::RunSample([areas, target] {
        auto* values = new std::array<double, 3>;
        for (int i = 0; i < 3; ++i) (*values)[i] = dock_look::SampleLuminance(areas[i]);
        if (!PostMessageW(target, kInkMessage, 0, reinterpret_cast<LPARAM>(values))) delete values;
    });
}

void Dock::UseInk(const double* values) {
    inkBusy = false;
    for (int piece = 0; piece < 3; ++piece) {
        double sampled = values[piece];
        if (sampled < 0) continue;
        const bool dark = dock_look::SampleDarkInk(sampled, inkKnown[piece], darkInk[piece]);
        const bool changed = dark != darkInk[piece];
        inkKnown[piece] = true;
        if (!changed) continue;
        darkInk[piece] = dark;
        if (piece == 0) DrawStart();
        else if (piece == 1) DrawApps();
        else DrawStatus();
    }
}

void Dock::DrawStatus() {
    if (!displayStatus) return;
    if (style::DockVertical()) {
        DrawSideStatus();
        return;
    }
    status.Draw([&](ID2D1DeviceContext* context) {
        Plate(context,{0,0,statusWidth,kHeight});
        PaintStatusInk(context);
        DrawStop(context, status.Handle());
    });
}

void Dock::PaintQuickStatus(ID2D1DeviceContext* context, float left, float centre) {
    if (duoStatus) {
        DrawDuo(context, centre);
        return;
    }
    if (network.present) {
        std::string kind = network.connected ? "wifi" : "wifi-disconnected";
        WifiMark mark;
        int signal = network.quality;
        mark.bars = signal < 0 ? 3 : signal >= 75 ? 3 : signal >= 40 ? 2 : signal > 0 ? 1 : 0;
        mark.generation = network.generation;
        mark.traffic = traffic;
        glyphs::Draw(context, kind, Ink(network.connected ? 1.f : .55f), D2D1::Point2F(left + 2 + 11, kHeight / 2), 22, &mark);
    }
    const char* sound = muted || volume <= 0 ? "mute" : volume <= 33 ? "volume-low" : "volume";
    glyphs::Draw(context, sound, Ink(), D2D1::Point2F(left + 2 + 22 + 10 + 9.5f, kHeight / 2), 19);
}

void Dock::PaintWirelessStatus(ID2D1DeviceContext*& context, const bool& quickTaken, auto& part) {
    if (updateWidth > 0) {
        float ux = updateX + updateWidth / 2;
        part(kUpdate, ux, [&] { glyphs::Draw(context, "windows-update", Ink(), D2D1::Point2F(ux, kHeight / 2), 18); });
    }
    // Quick settings: Wi-Fi 22 (margin 2 | 10) and volume 19 side by side, centred in the column.
    float quickWidth = inputX - quickX, group = 2 + 22 + 10 + 19, left = quickX + (quickWidth - group) / 2;
    if (!quickTaken) part(kQuick, quickX + quickWidth / 2, [&] {
    PaintQuickStatus(context, left, quickX + quickWidth / 2);
    });
    bool connected = false;
    int battery = ReadBattery(connected);
    if (powerWidth > 0 && !duoStatus) {
        float cx = powerX + powerWidth / 2, half = battery < 0 ? 35.f : 26.f;
        part(kPower, cx, [&] {
            PillOptions options = PowerOptions(battery, connected);
            const auto at = D2D1::RectF(cx - half, kHeight / 2 - 11.5f, cx + half, kHeight / 2 + 11.5f);
            const auto fitted = ChargeWithin(charge, at, D2D1::RectF(5, 4, statusWidth - 5, kHeight - 4));
            DrawBatteryPill(context, at, battery, connected, charging >= 0 ? &fitted : nullptr, &options);
        });
    }
    // The shortcuts: Glyph 17 in a 24x24 button each (show desktop among them).
    for (size_t i = 0; i < extras.size(); ++i) {
        float cx = extrasX + (ExtrasWidth(i) + ExtrasWidth(i + 1)) / 2;
        part(kExtra + int(i), cx, [&] {
            if (IsMeter(extras[i])) DrawMeter(context, extras[i], D2D1::Point2F(cx, kHeight / 2), Ink(), false);
            else glyphs::Draw(context, ShortcutGlyph(extras[i]), Ink(), D2D1::Point2F(cx, kHeight / 2), 17);
        });
    }
}

void Dock::PaintStatusTime(ID2D1DeviceContext*& context, const bool& clockTaken, auto& brush, auto& part) {
    // 한/A in 13 semibold, centred in its 24 column before the battery. While the charge animation grows the
    // battery over this column, the letter steps aside so it never covers the animation.
    if (inputWidth > 0) {
        float cx = inputX + inputWidth / 2;
        part(kInput, cx, [&] {
            draw::Label(context, inputLabel, inputLabel.size() > 1 ? 10.5f : 13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                        D2D1::RectF(inputX, 0, inputX + inputWidth, kHeight), Ink(), false);
        });
    }
    // the show-desktop strip, a faint 1x20 line at the left of the column right of the clock.
    if (stripWidth > 0) {
        float lineX = clockX + clockWidth + 3;
        Com<ID2D1SolidColorBrush> line;
        D2D1_COLOR_F ink = Ink(.35f);
        context->CreateSolidColorBrush(ink, line.Put());
        part(kDesktopStrip, lineX, [&] { context->FillRectangle(D2D1::RectF(lineX, kHeight / 2 - 10, lineX + 1, kHeight / 2 + 10), line.Get()); });
    }
    // Clock (DockClock, time and date): the time 12.5 semibold over the date 10.5, centred together.
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32] = L"", date[32] = L"";
    if(!style::companionBar)GetTimeFormatEx(loc::Locale(), 0, &now, this->seconds ? L"tt h:mm:ss" : L"tt h:mm", time, ARRAYSIZE(time));
    if(!style::companionBar)GetDateFormatEx(loc::Locale(), 0, &now, L"yyyy-MM-dd", date, ARRAYSIZE(date), nullptr);
    // DockClockMode: time over date, the time alone or the date alone.
    std::wstring text = style::companionBar ? companion_clock::Date(now) : clockMode == 1 ? std::wstring(time) : clockMode == 2 ? std::wstring(date) : std::wstring(time) + L"\n" + date;
    Com<IDWriteTextLayout> layout;
    auto* base = Text::Message(style::companionBar?companion_clock::kDateSize:12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
    if (base && SUCCEEDED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), base, clockWidth,
                                                                         kHeight, layout.Put()))) {
        if (!style::companionBar && clockMode != 1) {
            DWRITE_TEXT_RANGE second{clockMode == 2 ? 0u : UINT32(wcslen(time) + 1), UINT32(wcslen(date))};
            layout->SetFontSize(10.5f, second);
            layout->SetFontWeight(DWRITE_FONT_WEIGHT_NORMAL, second);
        }
        if (!clockTaken) part(kClock, clockX + clockWidth / 2, [&] { context->DrawTextLayout(D2D1::Point2F(clockX, 0), layout.Get(), brush.Get()); });
    }
}

void Dock::PaintStatusPress(ID2D1DeviceContext*& context, int& index, float& centreX, auto& body) {
    const ButtonPress& press = statusPress[index];
    const float chrome = charging >= 0 && centreX < powerX ? std::clamp(1 - charge.morph, 0.f, 1.f) : 1.f;
    if ((index == kPower && charging >= 0) || (press.AtRest() && chrome == 1)) {
        body();
        return;
    }
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    float s = press.scale.value;
    context->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(centreX, kHeight / 2)) * outer);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                              D2D1::IdentityMatrix(), press.opacity.value * chrome),
                       nullptr);
    body();
    context->PopLayer();
    context->SetTransform(outer);
}

void Dock::PaintStatusDot(ID2D1DeviceContext*& context, const bool& clockTaken) {
    // The notification badge (DockHost.noticeDot): a red #EF4C4C dot 15 across (20 for "9+") at the clock'"'"'s top right,
    // 2 down, with the count in bold 9 white; hidden while the notification centre is open.
    if (noticeBadge && noticeCount > 0 && !clockTaken) {
        std::wstring count = noticeCount > 9 ? L"9+" : std::to_wstring(noticeCount);
        float w = noticeCount > 9 ? 20.f : 15.f;
        D2D1_RECT_F dot = D2D1::RectF(clockX + clockWidth - w, 2, clockX + clockWidth, 17);
        Com<ID2D1SolidColorBrush> red;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBadgeRed), red.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(dot, 7.5f, 7.5f), red.Get());
        red->SetColor(D2D1::ColorF(colour::kWhite));
        draw::Label(context, count, 9, DWRITE_FONT_WEIGHT_BOLD, Align::Center, dot, D2D1::ColorF(colour::kWhite), false);
    }
}

void Dock::PaintStatusInk(ID2D1DeviceContext* context) {
    inkDark=darkInk[2];
    constexpr bool quickTaken=false,clockTaken=false;
    constexpr float gap=0;
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        // Each button scales about its centre and fades with Motion.Button while the pointer is on it.
        auto part = [&](int index, float centreX, const std::function<void()>& body) {
            PaintStatusPress(context, index, centreX, body);
        };
        // Tray: Glyph "up" 15, centred in its 32 column.
        // The tray key moves over as the quick settings column goes.
        float trayX = (kTrayX + lead) + (quickTaken ? gap : 0);
        part(kTray,trayX+kTrayWidth/2,[&] {
            const auto at=D2D1::Point2F(trayX+kTrayWidth/2,kHeight/2);
            D2D1_MATRIX_3X2_F before{};
            context->GetTransform(&before);
            if(style::companionBar)context->SetTransform(D2D1::Matrix3x2F::Rotation(180.f,at)*before);
            glyphs::Draw(context,"up",Ink(),at,15);
            if(style::companionBar)context->SetTransform(before);
        });
        const bool fadePinned = charging >= 0;
        if (fadePinned)
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                   D2D1::IdentityMatrix(), std::clamp(1 - charge.morph, 0.f, 1.f)), nullptr);
        pinnedTray.Draw(context, Ink(), quickTaken ? gap : 0);
        if (fadePinned)
            context->PopLayer();
        PaintWirelessStatus(context, quickTaken, part);
        PaintStatusTime(context, clockTaken, brush, part);
        PaintStatusDot(context, clockTaken);
}

void Dock::SetMediaInside(float width) {
    if (std::abs(width - mediaInside) < .5f) return;
    mediaInside = width;
    Layout();
    DrawStatus();
}

PillOptions Dock::PowerOptions(int battery, bool connected) {
    PillOptions options;
    options.coloredCharge = coloredCharging;
    if (battery >= 0) {
        if (custom::power.dockWatts) {
            double flow = custom::BatteryFlow();
            if (!std::isnan(flow)) options.watts = std::fabs(flow);
        }
        // The bolt fades out over ChargeTransitionMs after the charger is pulled (it appears at once when plugged in).
        int now = connected ? 1 : 0;
        if (lastConnected == 1 && now == 0) unplugAt = FrameClock::Milliseconds();
        lastConnected = now;
        if (connected && unplugAt) {
            unplugAt = 0;
            frame_timer::Stop(status.Handle(), kBoltTimer);
        }
        if (!connected && unplugAt) {
            double t = (FrameClock::Milliseconds() - unplugAt) / custom::power.transitionMs;
            if (t < 1 && style::Animations()) {
                options.bolt = float(1 - (1 - std::cos(t * 3.14159265)) / 2);
                frame_timer::Start(status.Handle(), kBoltTimer);
            } else {
                unplugAt = 0;
                options.bolt = 0;
            }
        }
    } else if (desktopWatts > 0) {
        options.watts = custom::DesktopDraw(desktopWatts);
    }
    return options;
}

void Dock::ScheduleClock() {
    if (!displayStatus || style::dexStyle) {
        KillTimer(status.Handle(), kClockTimer);
        return;
    }
    // The clock shows seconds (the owner's setting), so it wakes just after each second; nothing runs between.
    SYSTEMTIME now;
    GetLocalTime(&now);
    // Without them it wakes just after each minute.
    UINT wait = 1000 - now.wMilliseconds + 15 + (seconds && !style::companionBar ? 0 : (59 - std::min<int>(now.wSecond, 59)) * 1000);
    // live watts are redrawn every second even without the seconds hand.
    if (custom::power.dockWatts || (desktopWatts > 0 && custom::power.desktopLive)) wait = std::min<UINT>(wait, 1000 - now.wMilliseconds + 15);
    SetTimer(status.Handle(), kClockTimer, wait, nullptr);
}

int Dock::HitItem(int x) const {
    float dip = float(x) / apps.Scale();
    if (style::DexLowerBar()) {
        int slot = HitDex(dip);
        if (slot != -1) return slot;
    }
    if (!style::DexLowerBar() && searchButton && dip >= kSearchX && dip < kSearchX + kSearchWidth) return kSearchSlot;
    if (!style::DexLowerBar() && desktopsButton && dip >= desktopsX && dip < desktopsX + kSearchWidth) return kDesktopsSlot;
    for (size_t i = 0; i < items.size(); ++i) {
        float left = ItemX(i);
        if (dip >= left && dip < left + ItemWidth(i)) return int(i);
    }
    if (!hidden.empty() && dip >= moreX && dip < moreX + pitch) return kMoreSlot;
    return -1;
}

int Dock::HitStatus(int x) const {
    if (!displayStatus) return -1;
    float dip = float(x) / status.Scale();
    if (style::DockVertical()) return SideStatusHit(dip);
    if (charging >= 0 && powerWidth > 0 && !duoStatus) {
        bool connected = false;
        const float half = ReadBattery(connected) < 0 ? 35.f : 26.f;
        const float right = powerX + powerWidth / 2 + half;
        const auto at = D2D1::RectF(right - 2 * half, 10.5f, right, 33.5f);
        const auto fitted = ChargeWithin(charge, at, D2D1::RectF(5, 4, statusWidth - 5, kHeight - 4));
        const float left = right - (2 * half + (fitted.expandedWidth - 2 * half) * fitted.morph);
        if (dip >= left && dip < right)
            return kPower;
    }
    if (stripWidth > 0 && dip >= clockX + clockWidth && dip < statusWidth) return kDesktopStrip;
    if (lead > 0 && dip < kTrayX + lead) return kMediaLead;
    if (dip < kTrayX + lead || dip >= clockX + clockWidth) return -1;
    if (dip < kQuickX + lead) return kTray;
    if (updateWidth > 0 && dip >= updateX && dip < quickX) return kUpdate;
    if (dip < quickX) return -1;
    if (dip < inputX) return kQuick;
    if (dip < powerX) return kInput;
    if (dip < extrasX) return kPower;
    for (size_t i = 0; dip < clockX && i < extras.size(); ++i)
        if (dip < extrasX + ExtrasWidth(i + 1) || i + 1 == extras.size()) return kExtra + int(i);
    return kClock;
}

namespace {
// What was in front when the dock went away or came back: class and place only.
void LogCover(bool away, HWND window) {
    wchar_t name[64] = L"none";
    RECT box{};
    if (window) {
        GetClassNameW(window, name, ARRAYSIZE(name));
        GetWindowRect(window, &box);
    }
    char text[240];
    std::snprintf(text, sizeof(text), "%s: %s %ld,%ld,%ld,%ld style=%08lX", away ? "away for fullscreen" : "back from fullscreen", Narrow(name).c_str(),
                  box.left, box.top, box.right, box.bottom, window ? static_cast<unsigned long>(GetWindowLongPtrW(window, GWL_STYLE)) : 0ul);
    Log("dock", text);
}
}  // namespace

// Another program, or Windows after a mode change, can hide the dock's windows or take them from the top.
void Dock::KeepShown() {
    if (concealedFull || concealedTray || away) return;
    for (Surface* piece : {&start, &apps, &status}) {
        HWND window = piece->Handle();
        if (!piece->Visible() || !window) continue;
        const bool hidden = !IsWindowVisible(window), lowered = !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST);
        if (!hidden && !lowered) continue;
        Log("dock", hidden ? "a piece was hidden from outside, shown again" : "a piece had lost its place on top, raised again");
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

// Explorer can miss ABN_FULLSCREENAPP(FALSE) on a resize or process exit.
void Dock::RecheckFullscreen(HWND foreground) {
    if (!displayApps) return;
    if (!concealedFull) {
        if (!hideBorderless || !foreground || !DockDisplays::CoversComponent(foreground, Monitor())) return;
        if (GetWindowLongPtrW(foreground, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return;
        Conceal(true, concealedTray);
        fullscreenOwner = foreground;
        if (fullscreenChanged) fullscreenChanged(true);
        return;
    }
    // Start and Search temporarily take focus over the still-fullscreen app.
    // Windows' own Start or an overlay over it is not the app either: the app may be gone behind it.
    if (!foreground || DockDisplays::Passing(foreground)) foreground = fullscreenOwner;
    if (DockDisplays::CoversComponent(foreground, Monitor())) {
        fullscreenOwner = foreground;
        return;
    }
    Conceal(false, concealedTray);
    if (fullscreenChanged) fullscreenChanged(false);
}

// Who covers the screen is written down and, while something does, looked at again twice a second.
void Dock::WatchCover(bool fullscreen) {
    if (fullscreen && displayApps) {
        fullscreenOwner = DockDisplays::ExternalWindow(GetForegroundWindow());
        LogCover(true, fullscreenOwner);
        if (fullscreenOwner && DockDisplays::Passing(fullscreenOwner)) fullscreenOwner = nullptr;
        SetCoalescableTimer(apps.Handle(), kFullscreenCheck, 500, nullptr, 100);
    } else {
        KillTimer(apps.Handle(), kFullscreenCheck);
        if (displayApps) LogCover(false, DockDisplays::ExternalWindow(GetForegroundWindow()));
        fullscreenOwner = nullptr;
    }
}

void Dock::Conceal(bool fullscreen, bool tray) {
    if (tray != concealedTray && trayMirror) trayMirror(tray);
    bool was = concealedFull || concealedTray;
    if (fullscreen != concealedFull && apps.Handle()) {
        WatchCover(fullscreen);
    }
    concealedFull = fullscreen;
    concealedTray = tray;
    if (this == Origin()) StartKey::SetFullscreenActive(fullscreen);
    if (!fullscreen || tray) {
        fullRevealed = false;
    }
    bool now = concealedFull || concealedTray;
    if (was == now) return;
    if (now) {
        fullRevealed = false;
        FrameClock::Instance().Stop(&slideAway);
        KillTimer(apps.Handle(), kAutoHideTimer);
        SettleRow();
        previews.Close();
        if (overflow) overflow->Close();
        HideTip();
        start.Hide();
        apps.Hide();
        if (!style::companionBar || !companionStatusScene || tray) status.Hide();
        if (edge) ShowWindow(edge, SW_HIDE);
        presence = 0;
    } else if (autoHide && away) {
        if (edge) ShowWindow(edge, SW_SHOWNOACTIVATE);
    } else {
        FrameClock::Instance().Stop(&slideAway);
        away = false;
        presence = 1;
        ApplyPresence();
        AcceptFiles();
    if (displayApps) apps.Show();
        ShowSides();
        if (autoHide) Reveal();
    }
}

void Dock::RunShortcut(const std::wstring& key) {
    // ShellController.ShowDesktop toggles the desktop like Win+D.
    if (key == L"desktop") SendWinKey('D');
    else if (key == L"cast") SendWinKey('K');
    else if (key == L"capture") ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL);
    else if (key == L"manager" || IsMeter(key)) ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    else if (key == L"touch-keyboard") OpenTouchKeyboard();
    else if (shortcut) shortcut(key);
}

void Dock::ClickStatus(int part) {
    if (part == kTray && trayAction) {
        trayAction();
        return;
    }
    if (part == kUpdate) {
        menuOpen = true;
        const int choice = update_menu::Ask();
        menuOpen = false;
        update_menu::Do(choice);
        return;
    }
    if ((part == kQuick || part == kPower) && quickAction) {
        quickAction();
        return;
    }
    if (part == kClock && noticeAction) {
        noticeAction();
        return;
    }
    if (part == kInput) {
        custom::OpenInputSwitcher();
        return;
    }
    if (part == kMediaLead) {
        if (mediaLeadPressed) mediaLeadPressed();
        return;
    }
    if (part == kDesktopStrip) {
        custom::ToggleDesktop();
        return;
    }
    if (part >= kExtra && part - kExtra < int(extras.size())) {
        RunShortcut(extras[size_t(part - kExtra)]);
    }
    // Tray, quick settings and the notification centre come with their native panels.
}

void Dock::PreviewHover() {
    HideTip();
    KillTimer(apps.Handle(), kTipTimer);
    if (hover >= 0 && hover < int(items.size()) && items[size_t(hover)].windows.empty() && PlaceOf(items[size_t(hover)].pin) != Place::Divider) SetTimer(apps.Handle(), kTipTimer, 400, nullptr);
    if (hover < 0 || hover >= int(items.size())) {
        previews.Leave();
        return;
    }
    // The button in screen pixels: the apps pill's window and the item's column.
    RECT button = AppColumn(ItemX(size_t(hover)), ItemWidth(size_t(hover)));
    const Item& item = items[size_t(hover)];
    previews.Enter(PressKey(hover), item.pin.name, item.windows, button);
}

void Dock::ShowTip() {
    if (hover >= 0 && hover < int(items.size())) ui::ShowTip(apps.Handle(), items[size_t(hover)].pin.name);
}

void Dock::HideTip() { ui::HideTip(apps.Handle()); }

namespace {
// The FileDescription of a program, else its file name without the extension.
std::wstring ProgramName(const std::wstring& path) {
    DWORD ignored = 0, size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (size > 0) {
        std::vector<BYTE> block(size);
        struct Translation {
            WORD language, codepage;
        }* translations = nullptr;
        UINT length = 0;
        if (GetFileVersionInfoW(path.c_str(), 0, size, block.data()) &&
            VerQueryValueW(block.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) && length >= sizeof(Translation)) {
            wchar_t query[64];
            swprintf(query, 64, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations[0].language, translations[0].codepage);
            wchar_t* text = nullptr;
            if (VerQueryValueW(block.data(), query, reinterpret_cast<void**>(&text), &length) && text && length > 1) return text;
        }
    }
    size_t slash = path.find_last_of(L"\\/"), dot = path.find_last_of(L'.');
    std::wstring file = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
    return dot != std::wstring::npos && dot > slash ? file.substr(0, dot - (slash == std::wstring::npos ? 0 : slash + 1)) : file;
}
}  // namespace

void Dock::AddApplicationActions(auto& item, auto& ref, bool& onStart, auto& entries, auto& places, std::wstring& program,
    const rust::JumpList* jump) {
    // run as administrator, resolving KnownFolder GUIDs, direct paths, AppsFolder links, MSIX aliases and live windows.
    const bool ownProcess = IsOwnProcessItem(item);
    HWND firstWindow = item.windows.empty() ? nullptr : item.windows.front();
    std::wstring elevated = ownProcess ? std::wstring{} : ResolveElevationTarget(item.pin.appId, item.pin.target, item.pin.executable, firstWindow);
    bool canElevate = !elevated.empty();
    if (canElevate) entries.push_back({kElevate, L"관리자 권한으로 실행", "shield"});
    const bool endTask = otb_taskbar_end_task();
    AddWindowActions(item, program, endTask, entries);
    constexpr int kNewFolder = 74000;
    std::vector<std::wstring> folderIds;
    if (!ownProcess && data::Writable() && (!ref.appId.empty() || !ref.target.empty() || !ref.executable.empty())) {
        GlassMenuItem folders{kNewFolder - 1, loc::Say(L"앱 폴더에 추가", L"Add to app folder", L"アプリフォルダーに追加", L"添加到应用文件夹"), "folder"};
        folders.children.push_back({kNewFolder, loc::Say(L"새 앱 폴더", L"New app folder", L"新しいアプリフォルダー", L"新建应用文件夹"), "folder"});
        for (const auto& pin : pins) {
            if (PlaceOf(pin) != Place::Group || !groups::IsFolder(pin.target) || pin.hidden) continue;
            const auto& folder = groups::Of(pin.target);
            if (folder.apps.empty()) continue;
            folderIds.push_back(pin.target);
            folders.children.push_back({kNewFolder + int(folderIds.size()), folder.name, "folder", folder.apps.size() < 24});
        }
        entries.push_back(std::move(folders));
    }
    if (!ownProcess && item.pinned && data::Writable()) entries.push_back({kAddDivider, loc::Say(L"오른쪽에 구분선 넣기", L"Add a divider after it", L"右に区切り線を追加", L"在右侧添加分隔线"), "apps"});
    // As on the Windows taskbar the app itself, its pin and closing come last, next to the pointer (issue 15).
    entries.push_back({});
    if (!ownProcess) {
        entries.push_back({kOpenNew, L"새로 열기", "window"});
        entries.push_back({kPinDock, item.pinned ? L"독에서 고정 해제" : L"독에 고정", "pin", data::Writable()});
    }
    AddCloseAction(item, program, endTask, entries);
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice >= kNewFolder && size_t(choice - kNewFolder) <= folderIds.size()) {
        const auto id = choice == kNewFolder ? std::wstring{} : folderIds[choice - kNewFolder - 1];
        AddToAppFolder(id, Pin{ref.key, ref.name, ref.appId, ref.target, ref.executable});
        return;
    }
    if (RunWindowAction(choice, item, program, jump)) return;
    if (choice >= 1000 && size_t(choice - 1000) < places.size()) {
        ShellExecuteW(nullptr, L"open", places[size_t(choice - 1000)].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (choice == kBrowserWindow || choice == kBrowserPrivate) {
        ShellExecuteW(nullptr, L"open", program.c_str(), choice == kBrowserWindow ? L"--new-window" : L"--incognito", nullptr, SW_SHOWNORMAL);
    } else if (choice == kElevate && canElevate) {
        LaunchElevated(item.pin.appId, item.pin.target, item.pin.executable, firstWindow);
        Log("dock", "run as administrator " + Narrow(item.pin.name));
    } else if (choice == kOpenNew) {
        Log("dock", "open anew " + Narrow(item.pin.name));
        LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
    } else if (choice == kPinStart) {
        data::SetStartPinned(ref, !onStart);
    } else if (choice == kPinDock) {
        if (data::SetDockPinned(ref, !item.pinned)) ReloadPins();
    } else if (choice == kAddDivider) {
        AddDivider(item.pin.key);
    } else if (choice == kTaskManager) {
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (choice == kCloseWindows) {
        for (HWND window : item.windows)
            if (IsWindow(window)) admin::Close(window);
    }
}

void Dock::AddPinnedActions(auto& entries, auto& places) {
    std::vector<custom::Place> pinned, frequent;
    custom::ExplorerPlaces(pinned, frequent);
    for (auto* group : {&pinned, &frequent}) {
        if (group->empty()) continue;
        entries.push_back({0, group == &pinned ? L"고정됨" : L"자주 방문하는 사이트", nullptr, false});
        for (const auto& place : *group) {
            entries.push_back({1000 + int(places.size()), place.name, "folder"});
            places.push_back(place.path);
        }
    }
    if (const auto received = rust::Parted(otb_received()); !received.empty()) {
        GlassMenuItem list{950, L"최근 받은 파일", "history"};
        for (size_t i = 0; i < received.size(); ++i) {
            std::wstring name = received[i].substr(received[i].find_last_of(L'\\') + 1);
            if (name.size() > 44) name = name.substr(0, 28) + L"…" + name.substr(name.size() - 14);
            list.children.push_back({1000 + int(places.size()), i ? std::move(name) : std::wstring(L"다운로드 폴더 열기"), i ? "history" : "folder"});
            places.push_back(received[i]);
            if (!i && received.size() > 1) list.children.push_back({});
        }
        entries.push_back(std::move(list));
    }
    if (!entries.empty()) entries.push_back({});
}

void Dock::NameRunningApp(const Item& item, data::AppRef& ref) {
    // A running app's item carries its window title: the stored name is the app's (the catalog's, else the
    // program's description, else its file name). For a browser PWA, keep its shortcut/app name rather than
    // overwriting it with the host browser's name (Issue 37).
    const bool isWeb = webapp::IsWebApp(item.pin.appId, item.pin.target, item.pin.executable);
    if (isWeb && ref.target.empty()) {
        std::wstring lnk = webapp::FindStartMenuShortcut(item.pin.appId, item.pin.executable);
        if (!lnk.empty()) {
            ref.target = lnk;
            size_t slash = lnk.find_last_of(L"\\/");
            std::wstring stem = slash == std::wstring::npos ? lnk : lnk.substr(slash + 1);
            if (size_t dot = stem.find_last_of(L'.'); dot != std::wstring::npos) stem.resize(dot);
            if (!stem.empty()) ref.name = stem;
        }
    }
    auto names = LoadCatalogNames();
    auto found = names.find(Lower(item.pin.appId.empty() ? item.pin.executable : item.pin.appId));
    if (found != names.end()) ref.name = found->second;
    else if (!isWeb && !item.pin.executable.empty()) ref.name = ProgramName(item.pin.executable);
}

void Dock::AppMenu(Item item) {
    if (PlaceOf(item.pin) != Place::None) return PlaceMenu(item);
    // WindowPicker.Menu (dock: no window list, no administrator entry): open anew, the Start and dock pins, Task
    // Manager, and "창 닫기" while it has windows. The pins change the C# data files, so they are available only while
    // the C# app is not running (shell/DataStore).
    data::AppRef ref{item.pin.key, item.pin.name, item.pin.appId, item.pin.target, item.pin.executable};
    if (!item.pinned) {
        NameRunningApp(item, ref);
    }
    bool onStart = data::StartPinned(ref), writable = data::Writable();
    // File Explorer's pinned and frequent folders, or Whale's new-window tasks, before the usual entries.
    std::vector<GlassMenuItem> entries;
    std::vector<std::wstring> places;
    std::wstring program = item.pin.executable.empty() ? item.pin.target : item.pin.executable;
    std::unique_ptr<rust::JumpList> jump;
    if (custom::IsExplorer(item.pin.appId, program)) {
        AddPinnedActions(entries, places);
    } else if (jump = std::make_unique<rust::JumpList>(item.pin.appId, item.pin.executable, item.windows); AddJumpList(*jump, entries)) {
        // The app names its own tasks.
    } else if (custom::IsWhale(item.pin.name, program) && GetFileAttributesW(program.c_str()) != INVALID_FILE_ATTRIBUTES) {
        entries.push_back({0, L"작업", nullptr, false});
        entries.push_back({kBrowserWindow, L"새 창", "window"});
        entries.push_back({kBrowserPrivate, L"새 시크릿 창", "window"});
        entries.push_back({});
    }
    entries.push_back({kTaskManager, L"작업 관리자 열기", "window"});
    if (!IsOwnProcessItem(item))
        entries.push_back({kPinStart, onStart ? L"시작 화면에서 고정 해제" : L"시작 화면에 고정", "pin", writable});
    AddApplicationActions(item, ref, onStart, entries, places, program, jump.get());
}

void Dock::ActivateDockProcess(int& index) {
    if (index == kDexAppsSlot) {
        if (appsAction) appsAction();
        return;
    }
    if (index == kDexBackSlot) {
        HWND front = GetForegroundWindow();
        DWORD process = 0;
        GetWindowThreadProcessId(front, &process);
        if (front && process != GetCurrentProcessId())
            PostMessageW(front, WM_APPCOMMAND, reinterpret_cast<WPARAM>(front), MAKELPARAM(0, APPCOMMAND_BROWSER_BACKWARD));
        return;
    }
    if (index == kDexShowSlot) {
        SendWinKey('D');
        return;
    }
    if (index == kDesktopsSlot) {
        if (desktopsAction) desktopsAction();
        else SendWinKey(VK_TAB);
        return;
    }
    if (index == kSearchSlot) {
        if (searchAction) {
            searchAction();
            return;
        }
        SendWinKey('S');
        return;
    }
    if (index == kMoreSlot) {
        ToggleOverflow();
        return;
    }
    if (index < 0 || index >= int(items.size())) return;
    ClickItem(items[index]);
}

void Dock::Click(int index) {
    Select();
    if (index == kDexStartSlot) {
        if (startAction) startAction();
        else SendWinKey(0);
        return;
    }
    return ActivateDockProcess(index);
}

RECT Dock::IconOnScreen(const Item& item) const {
    // Its place in the row; an app kept in the overflow comes out of the "more" key.
    RECT box{};
    GetWindowRect(apps.Handle(), &box);
    float s = apps.Scale();
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].pin.key != item.pin.key || (items[i].width > 0 && items[i].windows != item.windows)) continue;
        // exactly where the icon is drawn (Paint): its centre is 20 down, not 22, and it may be grown by the
        // pointer or a press — the launch picture starts from that very picture, so it does not jump.
        const bool dex = style::DexLowerBar();
        const float iconSize = dex ? 28.f : kIcon;
        float x = ItemX(i) + SlideOf(item.pin.key), centre = x + pitch / 2;
        const DockPress* motion = PressOf(int(i));
        float cell = motion ? motion->cell.scale.value : 1.f;
        float icon = iconSize * cell * (motion ? motion->Scale() : 1.f), middle = dex?20+(motion?motion->lift:0)*cell:22+(20+(motion?motion->lift:0)-22)*cell;
        D2D1_RECT_F drawn = AppRect(D2D1::RectF(centre - icon / 2, middle - icon / 2, centre + icon / 2, middle + icon / 2));
        RECT result{box.left + LONG(drawn.left * s + .5f), box.top + LONG(drawn.top * s + .5f), box.left + LONG(drawn.right * s + .5f),
                    box.top + LONG(drawn.bottom * s + .5f)};
        Log("launch-bloom", "from " + std::to_string(result.left) + "," + std::to_string(result.top) + " " + std::to_string(result.right - result.left) + "x" +
                                std::to_string(result.bottom - result.top) + " (scale " + std::to_string(s) + (motion ? ", pressed" : "") + ")");
        return result;
    }
    D2D1_POINT_2F centre = AppPoint(moreX + pitch / 2, 20);
    LONG cx = box.left + LONG(centre.x * s), cy = box.top + LONG(centre.y * s), half = LONG(kIcon / 2 * s);
    return RECT{cx - half, cy - half, cx + half, cy + half};
}

std::wstring Dock::ProgramOf(const Item& item) const {
    std::wstring path = item.pin.executable;
    if (custom::IsExplorer(item.pin.appId, item.pin.executable)) return L"explorer.exe";
    if (path.empty() && !item.windows.empty()) {
        HWND window = item.windows.front();
        auto known = programs.find(window);
        if (known != programs.end()) {
            path = known->second;
        } else {
            DWORD id = 0;
            GetWindowThreadProcessId(window, &id);
            if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)) {
                wchar_t image[MAX_PATH] = L"";
                DWORD size = MAX_PATH;
                if (QueryFullProcessImageNameW(process, 0, image, &size)) path = image;
                CloseHandle(process);
            }
            programs[window] = path;
        }
    }
    size_t slash = path.find_last_of(L"\\/");
    std::wstring leaf = slash == std::wstring::npos ? path : path.substr(slash + 1);
    for (auto& c : leaf) c = wchar_t(towlower(c));
    return leaf;
}

void Dock::ActivateItemWindow(auto& item) {
    // The window in front right now, not the one seen at the last refresh: shell notices can arrive late.
    HWND now = GetForegroundWindow();
    auto front = std::find(item.windows.begin(), item.windows.end(), now);
    Log("dock", "click " + Narrow(item.pin.name) + " windows=" + std::to_string(item.windows.size()) +
                    (front != item.windows.end() ? " (in front)" : ""));
    // Custom ClickShowsPreview: an app with several windows opens its previews at once instead of cycling.
    if (custom::look.clickPreview && item.windows.size() > 1) {
        // A second click while they show closes them (the press already did).
        if (previewsAtPress) return;
        auto at = std::find_if(items.begin(), items.end(), [&](const Item& shown) { return shown.pin.key == item.pin.key; });
        if (at != items.end()) {
            RECT button = AppColumn(ItemX(size_t(at - items.begin())), ItemWidth(size_t(at - items.begin())));
            previews.ShowNow(PressKey(int(at - items.begin())), item.pin.name, item.windows, button);
            return;
        }
    }
    if (front != item.windows.end()) {
        if (item.windows.size() == 1) {
            if (!admin::Minimize(*front)) ShowWindowAsync(*front, SW_MINIMIZE);
        } else {
            // Several windows: each click brings the next one forward.
            CycleWindows(item, 1);
        }
    } else {
        HWND window = item.windows.front();
        bool arrives = IsIconic(window) && openingApp && !(flightHolds && flightHolds(window));
        if (!arrives || !openingApp(item.pin, IconOnScreen(item), window, [window] { ActivateWindow(window); })) ActivateWindow(window);
    }
}

void Dock::ClickItem(Item item) {
    if (PlaceOf(item.pin) != Place::None) return OpenPlace(item);
    // Ctrl+Shift+click starts it as administrator (as Windows' taskbar).
    if ((GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
        HWND firstWindow = item.windows.empty() ? nullptr : item.windows.front();
        if (LaunchElevated(item.pin.appId, item.pin.target, item.pin.executable, firstWindow)) {
            Log("dock", "run as administrator " + Narrow(item.pin.name));
            return;
        }
    }
    if (ModifiedClick(item)) return;
    if(ai_select::IsApp(item.pin.appId)){
        ai_select::Start();
        return;
    }
    if (item.windows.empty()) {
        // An app takes a moment to show its first window; a second press in that time must not start it twice.
        ULONGLONG now = GetTickCount64();
        auto started = launching.find(item.pin.key);
        if (started != launching.end() && started->second.Active(now)) return;
        auto failed = std::make_shared<std::atomic_bool>(false);
        launching[item.pin.key] = {now, failed};
        DrawApps();
        Log("dock", "launch " + Narrow(item.pin.name));
        if (openingApp) openingApp(item.pin, IconOnScreen(item), nullptr, nullptr);
        LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target,
                  [failed](bool started) { if (!started) failed->store(true); });
        return;
    }
    launching.erase(item.pin.key);
    return ActivateItemWindow(item);
}

bool Dock::TrackOverflowHover(WPARAM& wParam, LPARAM& lParam) {
    if (!dragKey.empty()) {
        DragMove();
        return true;
    }
    if (pressed >= 0 && (wParam & MK_LBUTTON) && DragStart(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) {
        DragMove();
        return true;
    }
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, apps.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int next = HitItem(Along(lParam));
    if (next != hover) {
        // Motion.Dock: MouseLeave settles to 1, MouseEnter to 1.08; a held press keeps its own state.
        if (hover != -1) presses[PressKey(hover)].Leave();
        // Resting on "more" opens the overflow after 220 ms; leaving it lets the panel close.
        if (next == kMoreSlot && !(overflow && overflow->Visible())) SetTimer(apps.Handle(), kMoreTimer, 220, nullptr);
        else KillTimer(apps.Handle(), kMoreTimer);
        if (overflow && next == kMoreSlot) overflow->KeepOpen();
        else if (overflow) overflow->ScheduleClose();
        hover = next;
        if (hover != -1 && hoverGrow) presses[PressKey(hover)].Enter();
        AnimateApps();
        PreviewHover();
    }
    return true;
}

bool Dock::ReleaseAppPress(LPARAM& lParam, LRESULT& result) {
    if (!dragKey.empty()) {
        DragEnd(true);
        result = 0;
        return true;
    }
    int was = pressed;
    pressed = -1;
    if (GetCapture() == apps.Handle()) ReleaseCapture();
    int at = HitItem(Along(lParam));
    if (was != -1) {
        // Released on the same button: the click bounce; released elsewhere: back to rest or hover.
        presses[PressKey(was)].Up(was == hover, at == was);
        AnimateApps();
    }
    if (at != -1 && at == was) Click(at);
    result = 0;
    return true;
}

bool Dock::UpdateWindowAttention(WPARAM& wParam, LPARAM& lParam) {
    // a window asking for attention glows red on its app until it is brought forward.
    HWND about = reinterpret_cast<HWND>(lParam);
    if (wParam == kShellFlash) {
        custom::NoteAttention(about);  // Claude's flash ends its answer in the Now Bar
        Icons::InvalidateWindow(about);
        if (about != GetForegroundWindow()) NoteFlash(about);
    } else if (wParam == HSHELL_REDRAW) {
        Icons::InvalidateWindow(about);
    } else if (wParam == HSHELL_WINDOWACTIVATED || wParam == kShellRudeActivated || wParam == HSHELL_WINDOWDESTROYED) {
        if (flashing.erase(about)) DrawApps();
        programs.erase(about);
        if (wParam == HSHELL_WINDOWDESTROYED) Icons::InvalidateWindow(about);
    }
    // Window created, destroyed, activated or retitled: read once, after the burst, away from this thread.
    window_table::Request(apps.Handle(), kRefreshMessage);
    return false;
}

bool Dock::RefreshFlashingApps() {
    const bool hadAttention = !flashing.empty();
    HWND front = GetForegroundWindow();
    for (auto it = flashing.begin(); it != flashing.end();) it = !IsWindow(*it) || *it == front ? flashing.erase(it) : std::next(it);
    ULONGLONG now = GetTickCount64();
    bool staleIcons = false;
    if (!master && now - iconStalePollAt >= 4000) {
        iconStalePollAt = now;
        staleIcons = Icons::RefreshStale();
        if (staleIcons && iconsChanged) iconsChanged();
    }
    if (!master) otb_mute_tick();
    if (apps.Visible() && !concealedFull && !concealedTray && presence > 0.f &&
        ((hadAttention && flashing.empty()) || !launching.empty() || staleIcons || AppSignalsChanged()))
        DrawApps();
    return true;
}

void Dock::NoteFlash(HWND window) {
    if (flashing.insert(window).second) SetTimer(apps.Handle(), kAttentionTimer, kAttentionMs, nullptr);
}

// The glow of the windows that ask, one step on. Nobody sees it while every display is off or the dock is away.
void Dock::PulseAttention() {
    if (flashing.empty()) {
        KillTimer(apps.Handle(), kAttentionTimer);
        return;
    }
    if (!otb_display_on() || !apps.Visible() || concealedFull || concealedTray || presence <= 0.f) return;
    if (paintedAppSignals.size() != items.size()) return DrawApps();
    const auto now = GetTickCount64();
    float scale = apps.Scale();
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& windows = items[i].windows;
        if (std::none_of(windows.begin(), windows.end(), [this](HWND window) { return flashing.count(window) > 0; })) continue;
        const float centre = ItemX(i) + SlideOf(items[i].pin.key) + pitch / 2;
        const float reach = kIcon * kHoverScale * (kAttentionReach + kAttentionSwell) + 1;
        bool loading = false;
        partItem = int(i);
        apps.DrawPart(AppRect(D2D1::RectF(centre - reach, 0, centre + reach, kHeight)), [&](ID2D1DeviceContext* context) { DrawDexOverflow(now, loading, scale, context); });
        partItem = -1;
        if (attentionDrawn) attentionDrawn();
    }
}

bool Dock::RefreshVisibleApps() {
    if (apps.Visible() && !concealedFull && !concealedTray && presence > 0.f) {
        if (!DrawLoadingParts()) DrawApps();
    }
    else loadingTimer = false;
    return loadingTimer;
}

void Dock::ShowDockMenu() {
    std::vector<GlassMenuItem> entries;
    entries.push_back({1, L"작업 관리자", "task-manager"});
    if (openAppSettings) entries.push_back({2, L"One TaskBar 설정", "settings"});
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice == 1) ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    else if (choice == 2 && openAppSettings) openAppSettings();
}

bool Dock::UpdatePreviewItems(LPARAM& lParam, LRESULT& result) {
    previews.Close();
    KillTimer(apps.Handle(), kTipTimer);
    HideTip();
    int at = HitItem(Along(lParam));
    if (at >= 0 && at < int(items.size())) AppMenu(items[at]);
    else if (at == kDexStartSlot) OpenStartMenu();
    else ShowDockMenu();
    result = 0;
    return true;
}

std::optional<bool> Dock::HandleAppShortcuts(UINT& message, LPARAM& lParam) {
    switch (message) {
    case kCoveredMessage:
        CoverChanged(lParam != 0);
        return true;
    case WM_WINDOWPOSCHANGED: {
        const auto* moved = reinterpret_cast<const WINDOWPOS*>(lParam);
        if (autoHide && hideCovered && moved && (moved->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE)) WatchCover();
        return std::nullopt;
    }
    case kDisplayMessage: {
        MSG pending;
        while (PeekMessageW(&pending, apps.Handle(), kDisplayMessage, kDisplayMessage, PM_REMOVE)) {}
        SetTimer(apps.Handle(), kSettleTimer, 120, nullptr);
        return true;
    }
    case WM_HOTKEY:
        DragEnd(false);
        return true;
    case WM_CAPTURECHANGED:
        if (!dragKey.empty() && reinterpret_cast<HWND>(lParam) != apps.Handle()) DragEnd(false);
        return false;
    }
    return std::nullopt;
}

// Timers that run once: something happens a moment after the last event.
bool Dock::HandleAppDelays(WPARAM wParam) {
    if (wParam == kSettleTimer) {
        KillTimer(apps.Handle(), kSettleTimer);
        Refresh();
        return true;
    }
    if (wParam == kAutoHideTimer) {
        CheckAutoHide();
        return true;
    }
    if (wParam == kMoreTimer) {
        KillTimer(apps.Handle(), kMoreTimer);
        if (hover == kMoreSlot && !(overflow && overflow->Visible())) ToggleOverflow();
        return true;
    }
    if (DropTimer(wParam)) return true;
    if (wParam == kTipTimer) {
        KillTimer(apps.Handle(), kTipTimer);
        ShowTip();
        return true;
    }
    if (wParam == kPlaceTimer) {  // waiting for a dropped app's window.
        PlaceWindow(pendingDrop.key);
        return true;
    }
    if (wParam == kIconTimer) {  // Debounced SHChangeNotify icon/association refresh.
        KillTimer(apps.Handle(), kIconTimer);
        if (Icons::MarkAppIconsStale() || Icons::RefreshStale()) {
            Refresh();
            if (iconsChanged) iconsChanged();
        }
        return true;
    }
    return false;
}

std::optional<bool> Dock::HandleAppTimers(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kFullscreenCheck) {
            RecheckFullscreen(DockDisplays::ExternalWindow(GetForegroundWindow()));
            return true;
        }
        if (wParam == kCoverPending) {
            LookForCover(DockDisplays::ExternalWindow(GetForegroundWindow()));
            return true;
        }
        if (wParam == kAttentionTimer) {
            PulseAttention();
            return true;
        }
        if (wParam == kSignalTimer) {
            // Reuse the existing badge tick for games that resize without an appbar event.
            if (hideBorderless && !concealedFull && displayApps)
                RecheckFullscreen(DockDisplays::ExternalWindow(GetForegroundWindow()));
            KeepShown();
            return RefreshFlashingApps();
        }
        return HandleAppDelays(wParam);
    }
    return std::nullopt;
}

std::optional<bool> Dock::HandleAppHover(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case kIconMessage: {
        // Coalesce bursts of shell icon/shortcut notifications during app installs or Electron updates.
        SetTimer(apps.Handle(), kIconTimer, 1200, nullptr);
        return true;
    }
    case kRefreshMessage: {
        MSG pending;
        while (PeekMessageW(&pending, apps.Handle(), kRefreshMessage, kRefreshMessage, PM_REMOVE)) {}
        // The same windows in the same order: only what their icons say may have changed.
        const bool same = displayApps && dragKey.empty() && launching.empty() && shownWindows == window_table::Latest() && foreground == GetForegroundWindow();
        if (same) DrawApps();
        else Refresh();
        return true;
    }
    case WM_MOUSEMOVE: {
        return TrackOverflowHover(wParam, lParam);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != -1) {
            presses[PressKey(hover)].Leave();
            hover = -1;
            AnimateApps();
        }
        previews.Leave();
        KillTimer(apps.Handle(), kTipTimer);
        KillTimer(apps.Handle(), kMoreTimer);
        if (overflow) overflow->ScheduleClose();
        HideTip();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> Dock::HandleAppButtons(UINT& message, LPARAM& lParam, LRESULT& result) {
    switch (message) {
    case WM_LBUTTONDOWN:
        previewsAtPress = previews.Visible();
        previews.Close();
        KillTimer(apps.Handle(), kTipTimer);
        HideTip();
        pressed = HitItem(Along(lParam));
        dragOrigin = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (pressed != -1) {
            SetCapture(apps.Handle());
            presses[PressKey(pressed)].Down();
            AnimateApps();
        }
        result = 0;
        return true;
    case WM_LBUTTONUP: {
        return ReleaseAppPress(lParam, result);
    }
    case WM_RBUTTONUP: {
        return UpdatePreviewItems(lParam, result);
    }
    }
    return std::nullopt;
}

// Explorer also reports fullscreen when a maximized window is minimised and the desktop is left in front, or while the
// taskbar or its overflow is: only a window that covers this screen sends the dock away.
void Dock::FullscreenAppChanged(bool entered, HWND front) {
    if (entered && !(front && !DockDisplays::Passing(front) && DockDisplays::CoversComponent(front, Monitor()))) {
        // The app itself may only now be coming to the front or taking its size, and is not reported again.
        coverLooks = 15;
        SetTimer(apps.Handle(), kCoverPending, 100, nullptr);
        return;
    }
    coverLooks = 0;
    KillTimer(apps.Handle(), kCoverPending);
    Conceal(entered, concealedTray);
    if (fullscreenChanged) fullscreenChanged(entered);
}

void Dock::LookForCover(HWND front) {
    if (front && !DockDisplays::Passing(front) && DockDisplays::CoversComponent(front, Monitor())) FullscreenAppChanged(true, front);
    else if (--coverLooks <= 0) KillTimer(apps.Handle(), kCoverPending);
}

bool Dock::AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == Icons::kReady) {
        MSG pending{};
        while (PeekMessageW(&pending, apps.Handle(), Icons::kReady, Icons::kReady, PM_REMOVE)) {}
        if (apps.Visible()) DrawApps();
        return true;
    }
    if (StopKey(message, w)) return true;
    if (message == shellHook) return UpdateWindowAttention(w, l);
    if (auto handled = HandleAppShortcuts(message, l)) return *handled;
    if (auto handled = HandleAppTimers(message, w)) return *handled;
    if (auto handled = HandleAppHover(message, w, l)) return *handled;
    if (auto handled = HandleAppButtons(message, l, result)) return *handled;
    if (message == WM_MBUTTONDOWN || message == WM_MBUTTONUP) return MiddleButton(message, l);
    if (message == WM_MOUSEWHEEL) return WheelOverApps(w, l);
    switch (message) {
    case kAppbarMessage:
        if (w == ABN_POSCHANGED && !reservingBand) {
            bandDirty = true;
            Layout();
            DrawApps();
        }
        if (w == ABN_FULLSCREENAPP) FullscreenAppChanged(l != 0, DockDisplays::ExternalWindow(GetForegroundWindow()));
        return true;
    case WM_DISPLAYCHANGE:
        if (!master) otb_screens_changed();
        [[fallthrough]];
    case WM_DPICHANGED:
        QueueDisplayReflow();
        return false;
    case kDisplayReflowMessage:
        displayReflowPosted = false;
        if (replace) Reserve(0);
        bandDirty = true;
        Layout();
        DrawApps();
        return true;
    case WM_CLOSE:
        PostQuitMessage(0);
        return true;
    default:
        return false;
    }
}

namespace {
constexpr int kClosedApp = 960, kClosedFolder = 970;
}

bool Dock::OpenStartMenu() {
    // The Start button's own menu: the app's settings, and (as the taskbar) a way back to Windows' taskbar.
    std::vector<GlassMenuItem> entries = {{1, L"One TaskBar 설정", "home"}};
    entries.push_back({5, L"화면 글자 복사", "smart-select"});
    entries.push_back({6, L"화면 색 추출", "dock-theme"});
    entries.push_back({7, L"화면 조각 고정", "pin"});
    entries.push_back({8, L"화면에서 크기 재기", "screenshot"});
    if (data::Writable()) entries.push_back({12, L"폴더를 작업표시줄에 고정", "folder"});
    if (data::Writable()) entries.push_back({13, loc::Say(L"열린 앱을 묶음으로 만들기", L"Make a group of the open apps", L"開いているアプリをグループにする", L"将打开的应用编为一组"), "apps"});
    // What was closed last, to be opened again.
    std::vector<Item> closed = Closed();
    const auto folders = rust::Parted(otb_folders_closed());
    if (!closed.empty() || !folders.empty()) {
        GlassMenuItem list{950, loc::Say(L"최근에 닫은 항목", L"Recently closed", L"最近閉じた項目", L"最近关闭的项目"), "history"};
        for (size_t i = 0; i < closed.size(); ++i) {
            data::AppRef ref{closed[i].pin.key, closed[i].pin.name, closed[i].pin.appId, closed[i].pin.target, closed[i].pin.executable};
            if (!closed[i].pinned) NameRunningApp(closed[i], ref);
            list.children.push_back({kClosedApp + int(i), ref.name, "window"});
        }
        if (!closed.empty() && !folders.empty()) list.children.push_back({});
        for (size_t i = 0; i < folders.size(); ++i) list.children.push_back({kClosedFolder + int(i), folders[i].substr(folders[i].find_last_of(L'\\', folders[i].size() - 2) + 1), "folder"});
        entries.push_back(std::move(list));
    }
    entries.push_back({3, L"창 배치 저장", "window"});
    entries.push_back({4, L"창 배치 복원", "window"});
    entries.push_back({10, L"열린 창 바둑판 정렬", "window"});
    if (otb_grid_kept()) entries.push_back({11, L"정렬 전 자리로 되돌리기", "history"});
    entries.push_back({9, L"화면 밖 창 가져오기", "second-screen"});
    if (replace) entries.push_back({2, L"윈도우 작업표시줄 복구", "window"});
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice >= kClosedFolder && choice < kClosedFolder + int(folders.size())) {
        shell::Open(folders[size_t(choice - kClosedFolder)]);
    } else if (choice >= kClosedApp && choice < kClosedApp + int(closed.size())) {
        const Pin& pin = closed[size_t(choice - kClosedApp)].pin;
        Log("dock", "open again");
        LaunchApp(pin.appId, pin.target.empty() ? pin.executable : pin.target);
    } else if (choice == 1) {
        if (openAppSettings) openAppSettings();
    } else if (choice >= 5 && choice <= 8) {
        otb_pick_start(choice - 5, rust::Lang());
    } else if (choice == 12) {
        PickFolder();
    } else if (choice == 13) {
        NewGroup();
    } else if (choice == 9) {
        otb_windows_gather(rust::Lang());
    } else if (choice == 10 || choice == 11) {
        otb_grid(choice == 11, rust::Lang());
    } else if (choice == 3 || choice == 4) {
        search::Command layout;
        layout.act = choice - 3;
        search::RunLayout(layout);
    } else if (choice == 2) {
        const int answer = MessageBoxW(nullptr,
                                       loc::Say(L"Windows 작업표시줄을 되돌리고 One TaskBar를 종료할까요?", L"Bring back the Windows taskbar and quit One TaskBar?",
                                                L"Windows のタスクバーを元に戻して One TaskBar を終了しますか?", L"要恢复 Windows 任务栏并退出 One TaskBar 吗?"),
                                       L"One TaskBar", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND);
        if (answer == IDYES) {
            takeover::Restore();
            PostQuitMessage(0);
        }
    }
    return true;
}

bool Dock::TrackStartBounds(LPARAM& lParam) {
    bool was = startDown;
    startDown = false;
    if (GetCapture() == start.Handle()) ReleaseCapture();
    if (!was) return true;
    RECT client;
    GetClientRect(start.Handle(), &client);
    bool inside = PtInRect(&client, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
    startPress.Up(inside, true);
    AnimateStart();
    if (!inside)
        return true;
    if (startAction) {
        startAction();
        return true;
    }
    return false;
}

void Dock::SendStartKeys() {
    INPUT keys[2]{};
    keys[0].type = keys[1].type = INPUT_KEYBOARD;
    keys[0].ki.wVk = keys[1].ki.wVk = VK_LWIN;
    keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, keys, sizeof(INPUT));
}

std::optional<bool> Dock::HandleStartPointer(UINT& message) {
    switch (message) {
    case WM_MOUSEMOVE:
        if (!startTracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, start.Handle(), 0};
            TrackMouseEvent(&track);
            startTracking = true;
        }
        if (!startHover) {
            startHover = true;
            startGrow.Start(1.09f, .22, 1);
            startPress.Enter();
            AnimateStart();
        }
        return true;
    case WM_MOUSELEAVE:
        startTracking = false;
        if (startHover) {
            startHover = false;
            startGrow.Start(1, .22, 1);
            startPress.Leave();
            AnimateStart();
        }
        return true;
    case WM_LBUTTONDOWN:
        startDown = true;
        SetCapture(start.Handle());
        startPress.Down();
        AnimateStart();
        return true;
    }
    return std::nullopt;
}

bool Dock::StartMessage(UINT message, WPARAM, LPARAM l, LRESULT&) {
    if (message == WM_LBUTTONDOWN) Select();
    if (auto handled = HandleStartPointer(message)) return *handled;
    switch (message) {
    case WM_RBUTTONUP: {
        return OpenStartMenu();
    }
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (startDown) {
            startDown = false;
            startPress.Up(false, true);
            AnimateStart();
        }
        if (message == WM_CANCELMODE && GetCapture() == start.Handle())
            ReleaseCapture();
        return true;
    case WM_LBUTTONUP: {
        if (TrackStartBounds(l)) return true;
        SendStartKeys();
        return true;
    }
    default:
        return false;
    }
}

void Dock::SetPinnedTray(std::shared_ptr<PinnedTraySource> source, std::function<void(const RECT&)> more) {
    pinnedTray.repaint = [this] { if (status.Visible()) DrawStatus(); };
    pinnedTray.more = std::move(more);
    pinnedTray.Attach(status.Handle(), std::move(source));
    Layout();
    DrawApps();
}

bool Dock::ShowStatusMenu() {
    // the status capsule's menu — a focus session for the Now Bar.
    std::vector<GlassMenuItem> entries;
    StatusTip(-1);
    AddStatusActions(statusHover, entries);
    if (custom::FocusRunning()) {
        entries.push_back({3, L"집중 세션 끝내기", "close"});
    } else {
        entries.push_back({4, L"집중 세션 15분", "focus"});
        entries.push_back({1, L"집중 세션 25분", "focus"});
        entries.push_back({2, L"집중 세션 50분", "focus"});
    }
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (RunStatusAction(choice)) return true;
    if (choice == 1) custom::StartFocus(25);
    else if (choice == 2) custom::StartFocus(50);
    else if (choice == 4) custom::StartFocus(15);
    else if (choice == 3) custom::EndFocus();
    return true;
}

void Dock::UpdateBatteryState() {
    // The charger came: BatteryAnimation.
    bool connected = false;
    int level = ReadBattery(connected);
    if ((level < 0 || !connected) && charging >= 0) {
        charging = -1;
        FrameClock::Instance().Stop(&charge);
    }
    if (level >= 0 && connectedBefore == 0 && connected) {
        PlayCharge();
        sound::PlayChosen("ChargeSoundEnabled", "ChargeSoundFile");
    }
    if (level >= 0) connectedBefore = connected ? 1 : 0;
}

bool Dock::TrackStatusHover(LPARAM& lParam) {
    if (!statusTracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, status.Handle(), 0};
        TrackMouseEvent(&track);
        statusTracking = true;
    }
    int next = HitStatus(Along(lParam));
    if (next != statusHover) {
        if (statusHover >= 0) statusPress[statusHover].Leave();
        statusHover = next;
        if (statusHover >= 0) statusPress[statusHover].Enter();
        StatusTip(statusHover);
        AnimateStatus();
    }
    return true;
}

bool Dock::ReleaseStatusPress(LPARAM& lParam) {
    int was = statusDown, at = HitStatus(Along(lParam));
    RECT client;
    GetClientRect(status.Handle(), &client);
    if (!PtInRect(&client, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}))
        at = -1;
    statusDown = -1;
    if (GetCapture() == status.Handle()) ReleaseCapture();
    if (was >= 0) {
        statusPress[was].Up(was == at);
        AnimateStatus();
    }
    if (was >= 0 && was == at) ClickStatus(at);
    return true;
}

bool Dock::RefreshPinnedStatus() {
    size_t before = pinnedTray.Count();
    if (pinnedTray.Update()) {
        if (before != pinnedTray.Count()) {
            Layout();
            DrawApps();
        } else if (status.Visible()) {
            DrawStatus();
        }
    }
    return true;
}

bool Dock::UpdateInputLabel() {
    if (!showInputLanguage) return true;
    std::wstring next = custom::InputLabel();
    if (next != inputLabel) {
        inputLabel = next;
        DrawStatus();
    }
    return false;
}

bool Dock::UpdateWifiStatus() {
    MSG pending;
    while (PeekMessageW(&pending, status.Handle(), WifiWatcher::kWifiMessage, WifiWatcher::kWifiMessage, PM_REMOVE)) {}
    ReadWifi();
    DrawStatus();
    return true;
}

std::optional<bool> Dock::HandleStatusTimers(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (statusDown >= 0) {
            Log("status", "press dropped by message " + std::to_string(message));
            statusPress[statusDown].Up(false);
            statusDown = -1;
            AnimateStatus();
        }
        if (message == WM_CANCELMODE && GetCapture() == status.Handle())
            ReleaseCapture();
        return true;
    case WM_TIMER:
        if (StatusInputTimer(wParam)) return true;
        if (wParam == kClockTimer) {
            DrawStatus();
            ScheduleClock();
        } else if (wParam == kWifiTimer) {
            ReadWifi();
            DrawStatus();
        } else if (wParam == kInkTimer) {
            SampleInk();
        } else if (wParam == kBoltTimer) {
            if (!unplugAt) frame_timer::Stop(status.Handle(), kBoltTimer);
            DrawStatus();
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> Dock::HandleStatusPointer(UINT& message, LPARAM& lParam) {
    switch (message) {
    case WM_MOUSEMOVE: {
        return TrackStatusHover(lParam);
    }
    case WM_MOUSELEAVE:
        statusTracking = false;
        StatusTip(-1);
        if (statusHover >= 0) {
            statusPress[statusHover].Leave();
            statusHover = -1;
            AnimateStatus();
        }
        return true;
    case WM_RBUTTONUP: {
        return ShowStatusMenu();
    }
    case WM_LBUTTONDOWN:
        statusDown = HitStatus(Along(lParam));
        StatusTip(-1);
        if (statusDown >= 0) {
            SetCapture(status.Handle());
            statusPress[statusDown].Down();
            AnimateStatus();
        }
        return true;
    case WM_LBUTTONUP: {
        return ReleaseStatusPress(lParam);
    }
    }
    return std::nullopt;
}

bool Dock::StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    if(style::companionBar&&statusFaceOwner && message>=WM_MOUSEFIRST && message<=WM_MOUSELAST)return true;
    if (message == PinnedTraySource::kChanged) {
        return RefreshPinnedStatus();
    }
    if (message == WM_MOUSEWHEEL) return WheelOverStatus(w);
    if (message == WM_MBUTTONDOWN || message == WM_MBUTTONUP) return MiddleOverStatus(message);
    if (takenK == 0 && pinnedTray.Message(message, l, status.Scale()))
        return true;
    if (message == WM_LBUTTONDOWN) Select();
    if (auto handled = HandleStatusTimers(message, w)) return *handled;
    if (auto handled = HandleStatusPointer(message, l)) return *handled;
    switch (message) {
    case kUpdateMessage:
        Layout();
        DrawStatus();
        return true;
    case kInkMessage: {
        std::unique_ptr<std::array<double, 3>> values(reinterpret_cast<std::array<double, 3>*>(l));
        UseInk(values->data());
        return true;
    }
    case kInputMessage:
        UpdateInputLabel();
        return true;
    case AudioWatcher::kVolumeMessage:
        volume = int(w);
        muted = l != 0;
        DrawStatus();
        return true;
    case AudioWatcher::kDeviceMessage:
        audio->Rebind();
        return true;
    case WifiWatcher::kWifiMessage:
        return UpdateWifiStatus();
    case WM_POWERBROADCAST:
        UpdateBatteryState();
        DrawStatus();
        return false;
    default:
        return false;
    }
}

}  // namespace otb

namespace otb {

void Dock::LoadDockOptions(auto& settings) {
    duoPhase = -1;
    searchButton = settings["DockSearchButton"].Bool(true);
    desktopsButton = settings["DockDesktopsButton"].Bool(true);
    hideBorderless = settings["HideBorderlessFullscreen"].Bool(false);
    behindDock = settings["MaximizedBehindDock"].Bool(false);
    hideCovered = settings["DockHideCovered"].Bool(false);
    systemStart = settings["NativeStartButton"].Bool(false);
    MONITORINFO display{sizeof(display)};
    localWindowsOnly = settings["SecondaryDockOpenWindowsOnly"].Bool(false) && GetMonitorInfoW(Monitor(), &display) &&
                       !(display.dwFlags & MONITORINFOF_PRIMARY);
    combine = std::clamp(int(settings["DockCombine"].Number(0)), 0, 2);
    clockMode = std::clamp(int(settings["DockClockMode"].Number(0)), 0, 2);
    edgeGap = float(std::clamp(int(settings["DockEdgeGap"].Number(12)), 0, 40));
    startGap = float(std::clamp(int(settings["DockStartGap"].Number(12)), 0, 40));
    appsLeft = settings["DockAlignLeft"].Bool(false);
    startLogo = settings["StartIconWindows"].Bool(false);
    desktopStrip = settings["ShowDesktopButton"].Bool(false);
    coloredCharging = settings["DockChargingColor"].Bool(false);
    middleClick = std::clamp(int(settings["DockMiddleClick"].Number(0)), 0, 2);
    wheelWindows = settings["DockWheelWindows"].Bool(true);
    wheelVolume = settings["DockWheelVolume"].Bool(true);
    if (settings.Has("DockPerDisplay")) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(Monitor(), &info)) {
            const auto id = Narrow(rust::Take(otb_display_key(info.szDevice, wcslen(info.szDevice))));
            const auto& profile = settings["DockPerDisplay"][id];
            auto read = [&](const char* key, int limit = 3) {
                double value = profile[key].Number(0);
                return value >= 1 && value <= limit && int(value) == value ? int(value) : 0;
            };
            const auto options = otb_display_options(
                {combine, clockMode, searchButton, desktopsButton, hideCovered, seconds, desktopStrip, int(edgeGap), int(startGap),
                 hoverGrow, runningDots, noticeBadge, coloredCharging, middleClick, wheelWindows, wheelVolume, startLogo},
                {read("DockCombine"), read("DockClockMode"), read("DockSearchButton"), read("DockDesktopsButton"), read("DockHideCovered"),
                 read("Seconds"), read("ShowDesktopButton"), read("DockEdgeGap", 11), read("DockStartGap", 11),
                 read("Hover"), read("RunningDots"), read("NotificationBadge"), read("DockChargingColor"),
                 read("DockMiddleClick"), read("DockWheelWindows"), read("DockWheelVolume"), read("StartIconWindows")});
            combine = options.combine;
            clockMode = options.clock;
            searchButton = options.search;
            desktopsButton = options.desktops;
            hideCovered = options.covered;
            seconds = options.seconds;
            desktopStrip = options.strip;
            edgeGap = float(options.edgeGap);
            startGap = float(options.startGap);
            hoverGrow = options.hover;
            runningDots = options.running;
            noticeBadge = options.badge;
            coloredCharging = options.charge;
            middleClick = options.middle;
            wheelWindows = options.wheelWindows;
            wheelVolume = options.wheelVolume;
            startLogo = options.logo;
        }
    }
    spacing = float(std::clamp(int(settings["DockSpacing"].Number(12)), 0, 16));
    showInputLanguage = settings["DockInputLanguage"].Bool(false);
    if (showInputLanguage && !duoStatus && !style::dexStyle && displayStatus) {
        if (status.Handle()) custom::WatchInputLabel(status.Handle(), kInputMessage);
        inputLabel = custom::InputLabel();
    } else {
        if (!master && displayStatus) custom::WatchInputLabel(nullptr, 0);
        inputLabel.clear();
        if (!showInputLanguage) custom::StopInputIndicator();
    }
    // DockStatusItems.Clean: known keys, once each, four at most.
    extras.clear();
    for (const auto& entry : settings["DockStatusItems"].Items()) {
        std::wstring key = entry.String();
        if (extras.size() < 4 && ShortcutGlyph(key) && std::find(extras.begin(), extras.end(), key) == extras.end()) extras.push_back(key);
    }
    WatchMeters(OnBattery());
    if (!master && replace) {
        const char* const keys[] = {"HotCornerTopLeft", "HotCornerTopRight", "HotCornerBottomLeft", "HotCornerBottomRight"};
        int corners[4];
        for (int i = 0; i < 4; ++i) corners[i] = std::clamp(int(settings[keys[i]].Number(0)), 0, kCornerCount - 1);
        StartKey::SetCorners(corners);
        StartKey::SetLockKeys(settings["LockKeyNotice"].Bool(false));
        StartKey::SetFindMouse(settings["FindMouse"].Bool(false));
        static const int kDarker[] = {20, 35, 50};
        otb_darker_set(settings["ScreenDarker"].Bool(false) ? kDarker[std::clamp(int(settings["ScreenDarkerLevel"].Number(0)), 0, 2)] : 0);
        otb_edge_set(settings["ActiveWindowEdge"].Bool(false), colour::kBlue);
        otb_alt_drag_set(settings["AltDragWindows"].Bool(false), 0x4F54424B);
        otb_keys_shown_set(settings["ShowKeys"].Bool(false));
        otb_clicks_set(settings["ShowClicks"].Bool(false));
        otb_screens_keep(settings["KeepWindowPlaces"].Bool(false));
        clipboard_history::ShelveShots(settings["ShotShelf"].Bool(false));
        clipboard_history::KeepImages(settings["ClipboardImages"].Bool(false));
        otb_reminders_set(settings["BreakReminder"].Number(0), settings["BatteryFullAlert"].Number(0), settings["BatteryLowAlert"].Number(0), rust::Lang());
        static const int kDark[] = {25, 45, 65};
        otb_dim_set(settings["DimOthers"].Bool(false) ? kDark[std::clamp(int(settings["DimOthersLevel"].Number(1)), 0, 2)] : 0);
    }
    if (!master) StartKey::SetDockKeys(replace && settings["DockNumberKeys"].Bool(true));
    if (!master) StartKey::SetDockFocus(replace);
    style::Reload();
    if (connectedBefore < 0) {
        bool connected = false;
        if (ReadBattery(connected) >= 0) connectedBefore = connected ? 1 : 0;
    }
}

void Dock::ReadSettings() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // Glass95.DockForeground until the backdrop is read: dark words on the pale dock, white on the dark one.
    style::Reload();
    for (int piece = 0; piece < 3; ++piece) {
        inkKnown[piece] = false;
        darkInk[piece] = dock_look::DefaultDarkInk();
    }
    hoverGrow = settings["Hover"].Bool(true);
    runningDots = settings["RunningDots"].Bool(true);
    seconds = settings["Seconds"].Bool(true);
    noticeBadge = settings["NotificationBadge"].Bool(true);
    chargeAnimation = settings["ChargeAnimation"].Bool(true);
    if (!chargeAnimation) {
        charging = -1;
        FrameClock::Instance().Stop(&charge);
    }
    windowDrop = settings["DockWindowDrop"].Bool(true);
    duoStatus = settings["DuoStatusIcon"].Bool(false);
    LoadDockOptions(settings);
}

void Dock::SetDisplayParts(bool showApps, bool showStatus) {
    if (displayApps == showApps && displayStatus == showStatus) return;
    if (displayApps != showApps && concealedFull) {
        Conceal(false, concealedTray);
        if (fullscreenChanged) fullscreenChanged(false);
    }
    displayApps = showApps;
    displayStatus = showStatus;
    if (!displayApps) {
        start.Hide();
        apps.Hide();
        SetAutoHide(false);
        Reserve(0);
    }
    if (!displayStatus) status.Hide();
    Layout();
    ReadWifi();
    ScheduleClock();
    if (!concealedFull && !concealedTray && !away) {
        AcceptFiles();
    if (displayApps) apps.Show();
        ShowSides();
    }
}

void Dock::ApplySettings() {
    ReadSettings();
    Refresh();
    DrawApps();
    DrawStart();
    DrawStatus();
    ScheduleClock();
    SampleInk();
    if (autoHide) {
        WatchCover();
        if (!away) SetTimer(apps.Handle(), kAutoHideTimer, 150, nullptr);
        else if (hideCovered && !covered) Present(true);
    }
}

void Dock::SetNoticeCount(int count) {
    if (count == noticeCount) return;
    const bool resize = style::DockVertical() && displayStatus && noticeBadge && ((noticeCount > 0) != (count > 0));
    noticeCount = count;
    if (resize && status.Handle()) Layout();
    else DrawStatus();
    if (noticeMirror) noticeMirror(count);
}

void Dock::SetCompanionStatusScene(float opacity, bool interactive) {
    companionStatusScene = style::companionBar;
    status.SetScenePresentation(opacity, interactive);
}

RECT Dock::PlaceCompanionStatus(const RECT& lane) {
    if (!EqualRect(&lane,&companionStatusLane)) {
        companionStatusLane=lane;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromRect(&lane,MONITOR_DEFAULTTOPRIMARY),&info);
        LayoutCompanionTopStatus(info);
    }
    if(style::companionBar&&statusFaceOwner&&!IsRectEmpty(&companionStatusPanel))return companionStatusPanel;
    RECT box{};
    if(style::companionBar && !IsRectEmpty(&companionStatusLane) && status.VisibleFootprint(box)) {
        box.right=box.left+LONG(std::lround(statusWidth*status.Scale()));
        box.bottom=box.top+LONG(std::lround(kHeight*status.Scale()));
    }
    return box;
}

void Dock::LayoutCompanionTopStatus(const MONITORINFO&) {
    if(!style::companionBar)return;
    const auto lane=companionStatusLane;
    if(!displayStatus||(concealedFull&&!companionStatusScene)||concealedTray||IsRectEmpty(&lane)||statusWidth<=0) {
        status.Hide();
        return;
    }
    if(statusFaceOwner)return; // preserve the seam while this source is painted by a panel
    status.SetSmoothViewport(true);
    const HMONITOR monitor=MonitorFromRect(&lane,MONITOR_DEFAULTTOPRIMARY);
    const float pixels=std::min(float(lane.bottom-lane.top)/kHeight,
                                float(lane.right-lane.left)/statusWidth);
    const float density=float(GetDpiForWindow(status.Handle()))/96.f;
    const float zoom=pixels/std::max(.5f,density);
    status.SetZoom(zoom);
    status.UseMonitorDpi(monitor);
    const int w=std::min(int(lane.right-lane.left),int(std::lround(statusWidth*status.Scale())));
    const int h=std::min(int(lane.bottom-lane.top),int(std::lround(kHeight*status.Scale())));
    if(w<1||h<1){status.Hide();return;}
    const LONG y=lane.top+(lane.bottom-lane.top-h)/2;
    const int fringe=status.ViewportFringe();
    const RECT desired{lane.left,y,lane.left+w+fringe,y+h+fringe};
    RECT old{};
    GetWindowRect(status.Handle(),&old);
    if(!EqualRect(&old,&desired))status.Place(desired.left,y,w+fringe,h+fringe);
    status.SetGlassShape({0,0,statusWidth,kHeight},kRadius);
    status.SetInputArea({0,0,statusWidth,kHeight},kRadius);
    status.SetContentMotion(1.f,1.f,.5f,.5f,0);
    status.SetPlateOpacity(1.f);
    status.SetBackdropOpacity(1.f);
    DrawStatus();
    status.Show();
}

bool Dock::CompanionStatusHit(POINT screen) const {
    return style::companionBar&&!statusFaceOwner&&!IsRectEmpty(&companionStatusLane)&&status.ElasticContains(screen);
}

RECT Dock::CompanionStatusSource() const {
    RECT box{};
    if(!style::companionBar||IsRectEmpty(&companionStatusLane)||!status.VisibleFootprint(box))return {};
    box.right=box.left+LONG(std::lround(statusWidth*status.Scale()));
    box.bottom=box.top+LONG(std::lround(kHeight*status.Scale()));
    return box;
}

void Dock::ClaimStatusFace(const void* owner) {
    if(!style::companionBar||!owner)return;
    statusFaceOwner=owner;
    companionStatusPanel={};
    status.SetPresentation(0,false);
}

void Dock::ReflowStatusFace(const void* owner,const RECT& visible) {
    if(statusFaceOwner!=owner||EqualRect(&companionStatusPanel,&visible))return;
    companionStatusPanel=visible;
    if(companionStatusFootprintChanged)companionStatusFootprintChanged();
}

void Dock::ReleaseStatusFace(const void* owner) {
    if(statusFaceOwner!=owner)return;
    statusFaceOwner=nullptr;
    companionStatusPanel={};
    status.SetPresentation(1,true);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(Monitor(),&info);
    LayoutCompanionTopStatus(info);
    if(companionStatusFootprintChanged)companionStatusFootprintChanged();
}

void Dock::PaintStatusSource(ID2D1DeviceContext* context,const D2D1_RECT_F& frame,float alpha) {
    if(statusWidth<=0||frame.right<=frame.left||frame.bottom<=frame.top||alpha<=0)return;
    D2D1_MATRIX_3X2_F saved{};
    context->GetTransform(&saved);
    const auto scale=D2D1::Matrix3x2F::Scale((frame.right-frame.left)/statusWidth,(frame.bottom-frame.top)/kHeight);
    context->SetTransform(scale*D2D1::Matrix3x2F::Translation(frame.left,frame.top)*saved);
    auto layer=D2D1::LayerParameters1();
    layer.opacity=alpha;
    if(alpha<.999f)context->PushLayer(layer,nullptr);
    PaintStatusInk(context);
    if(alpha<.999f)context->PopLayer();
    context->SetTransform(saved);
}

RECT Dock::CompanionStatusControl(bool notifications) const {
    RECT box{};
    if(!style::companionBar||IsRectEmpty(&companionStatusLane)||!status.VisibleFootprint(box))return {};
    const LONG origin=box.left;
    const float scale=status.Scale();
    box.left=origin+LONG(std::lround((notifications?clockX:quickX)*scale));
    box.right=origin+LONG(std::lround((notifications?clockX+clockWidth:inputX)*scale));
    box.bottom=box.top+LONG(std::lround(kHeight*scale));
    return box;
}

RECT Dock::TrayChevron() const {
    if (Origin() != this) return Origin()->TrayChevron();
    RECT box{};
    GetWindowRect(status.Handle(), &box);
    float scale = status.Scale();
    if (style::DockVertical()) {
        box.top += LONG(2 * scale);
        box.bottom = box.top + LONG(22 * scale);
    } else {
        box.left += LONG((kTrayX + lead) * scale);
        box.right = box.left + LONG(kTrayWidth * scale);
    }
    return box;
}

}  // namespace otb
