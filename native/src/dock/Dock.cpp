#include "system/SoundFile.h"
#include "ui/Loc.h"
#include "dock/Dock.h"
#include "dock/DexLayout.h"
#include "shell/AdminSupport.h"
#include "dock/DockDisplays.h"

#include <shellapi.h>
#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <functional>
#include <thread>
#include <cwctype>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/Icons.h"
#include "system/AudioWatcher.h"
#include "system/WifiWatcher.h"
#include "ui/BatteryPill.h"
#include "dock/DuoStatus.h"
#include "ui/Draw.h"
#include "shell/DataStore.h"
#include "shell/StartData.h"
#include "ui/GlassMenu.h"
#include "ui/Glyphs.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"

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
constexpr float kHeight = 44, kItem = kAppPitch, kIcon = 30, kSearchX = 10, kSearchWidth = 42, kGroupGap = kAppGroupGap;
constexpr float kTrailing = 22, kDividerGap = 6, kStartSize = 40, kStartGap = 12, kBottom = 12;
constexpr float kRadius = 22, kStatusInset = 7, kTrayWidth = 32, kExtraWidth = 24;
constexpr float kHoverScale = 1.08f;
constexpr UINT_PTR kClockTimer = 1, kWifiTimer = 2, kInkTimer = 3;
constexpr UINT kInkMessage = WM_APP + 43;
// The status pill's left columns (the right ones follow its width, Dock::Layout).
constexpr float kTrayX = kStatusInset, kQuickX = kTrayX + kTrayWidth;

// DockStatusItems.Choices: key and glyph.
const char* ShortcutGlyph(const std::wstring& key) {
    if (key == L"bluetooth") return "bluetooth";
    if (key == L"buds") return "earbuds";
    if (key == L"calendar") return "calendar";
    if (key == L"capture") return "screenshot";
    if (key == L"manager") return "task-manager";
    if (key == L"settings") return "home";
    if (key == L"touch-keyboard") return "keyboard";
    if (key == L"cast") return "cast";
    if (key == L"desktop") return "show-desktop";
    return nullptr;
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
constexpr UINT kAppbarMessage = WM_APP + 42;

// The ink of the piece being drawn: white, or the C# Paint.OnLight rgb(25,34,30) over a light backdrop (DockAdaptiveInk).
bool inkDark = false;
D2D1_COLOR_F Ink(float alpha = 1) {
    return inkDark ? D2D1::ColorF(25 / 255.f, 34 / 255.f, 30 / 255.f, alpha) : D2D1::ColorF(0xFFFFFF, alpha);
}
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(0xFFFFFF, alpha); }

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

// Glass background shared by the three pieces (capsule corners).
void Plate(ID2D1DeviceContext* context, const D2D1_RECT_F& box) { material::DockPlate(context, box, kRadius); }

int Battery(bool& connected) {
    SYSTEM_POWER_STATUS power{};
    connected = false;
    if (!GetSystemPowerStatus(&power) || power.BatteryLifePercent > 100) return -1;
    connected = power.ACLineStatus == 1;
    return power.BatteryLifePercent;
}

bool OnBattery() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
}

D2D1_COLOR_F Hex(UINT32 argb) {
    return D2D1::ColorF(((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, (argb >> 24) / 255.f);
}

float TextWidth(const std::wstring& text, IDWriteTextFormat* format) {
    Com<IDWriteTextLayout> layout;
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, 1000, 100, layout.Put())))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

void DrawBattery(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int level, bool connected, const BatteryCharge* charge = nullptr) {
    DrawBatteryPill(context, rect, level, connected, charge);
}
}  // namespace

std::wstring DockIconSource(const Pin& pin) {
    if (!pin.appId.empty() && pin.appId.find(L'\\') == std::wstring::npos) return L"shell:AppsFolder\\" + pin.appId;
    if (!pin.target.empty()) return pin.target;
    return pin.executable;
}

float Dock::SlideOf(const std::wstring& key) const {
    auto found = slides.find(key);
    return found == slides.end() ? 0.f : found->second.value;
}

Dock::Dock(bool replace, HMONITOR monitor, bool showApps, bool showStatus)
    : fixedMonitor(monitor), replace(replace), displayApps(showApps), displayStatus(showStatus),
      start(L"One TaskBar · start", false, true),
      apps(L"One TaskBar · apps", false, true),
      status(L"One TaskBar · status", false, true) {
    for (Surface* piece : {&start, &apps, &status}) piece->SetDockGlass();
    pins = LoadDockPins();
    apps.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return AppsMessage(m, w, l, r); });
    start.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StartMessage(m, w, l, r); });
    status.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StatusMessage(m, w, l, r); });
    shellHook = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterShellHookWindow(apps.Handle());
    audio.reset(new AudioWatcher(status.Handle()));
    audio->Read(volume, muted);
    wifi.reset(new WifiWatcher(status.Handle()));
    ReadWifi();
    ReadSettings();
    Refresh();
    if (displayApps) apps.Show();
    ShowSides();
    ScheduleClock();
    SampleInk();
}

Dock::~Dock() {
    pinnedTray.Detach();
    if (selected == this) selected = nullptr;
    for (const void* key : {static_cast<const void*>(&apps), static_cast<const void*>(&start), static_cast<const void*>(&status),
                            static_cast<const void*>(&slides), static_cast<const void*>(&charge), static_cast<const void*>(&duoPhase)})
        FrameClock::Instance().Stop(key);
    FrameClock::Instance().Stop(&slideAway);
    if (edge) DestroyWindow(edge);
    DeregisterShellHookWindow(apps.Handle());
    if (appbar) {
        APPBARDATA data{sizeof(data)};
        data.hWnd = apps.Handle();
        SHAppBarMessage(ABM_REMOVE, &data);
    }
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

void Dock::Refresh() {
    if (!displayApps) {
        Layout();
        return;
    }
    // A dragged row is not rebuilt under the pointer; the drop refreshes it.
    if (!dragKey.empty()) return;
    foreground = GetForegroundWindow();
    auto windows = ListAppWindows();
    std::vector<Item> next;
    for (const auto& pin : pins) next.push_back(Item{pin, {}, true});
    for (const auto& window : windows) {
        Item* owner = nullptr;
        for (auto& item : next) {
            bool sameId = !item.pin.appId.empty() && !window.appId.empty() && Lower(item.pin.appId) == Lower(window.appId);
            bool sameExe = !item.pin.executable.empty() && Lower(item.pin.executable) == Lower(window.executable);
            if (sameId || sameExe) {
                owner = &item;
                break;
            }
        }
        if (!owner) {
            // A running app that is not pinned goes after the pins, one item per app.
            for (auto& item : next) {
                if (!item.pinned && Lower(item.pin.executable) == Lower(window.executable) && item.pin.appId == window.appId) {
                    owner = &item;
                    break;
                }
            }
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
    // The row as it now stands, logged when it changes (probes find items by name from it).
    std::string order;
    for (const auto& item : items) order += Narrow(item.pin.name) + (item.windows.empty() ? "" : "*") + "|";
    if (order != loggedOrder) {
        loggedOrder = order;
        Log("dock-order", order);
    }
    Layout();
    DrawApps();
}

void Dock::Layout() {
    HMONITOR monitor = Monitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    // DockSizing: the whole dock is drawn at the chosen size.
    for (Surface* piece : {&start, &apps, &status}) {
        piece->SetZoom(style::DockZoom());
        piece->UseMonitorDpi(monitor);
        piece->SetBackdropHidden(!dock_look::Blurred());
        piece->SetBackdropBlur(dock_look::Blur());
    }
    float scale = apps.Scale();
    desktopsX = searchButton ? kSearchX + kSearchWidth : kSearchX;
    appFirst = kSearchX + (searchButton ? kSearchWidth : 0) + (desktopsButton ? kSearchWidth : 0);
    pitch = style::dexStyle ? dex::Pitch : kItem;
    groupGap = style::dexStyle ? dex::GroupGap : kGroupGap;
    if (style::dexStyle) {
        LayoutDex(info);
        return;
    }
    if (presence >= 1 && !concealedFull && !concealedTray && apps.Visible()) ShowSides();
    if (style::DockVertical()) {
        LayoutSide(info);
        return;
    }
    float screenWidth = float(info.rcMonitor.right - info.rcMonitor.left) / scale;
    // DockLayout.StatusSize and the columns from the right.
    bool connected = false;
    // PowerDisplay.Slot: 58 for a battery, 78 for a typed-in wattage.
    powerWidth = duoStatus ? 0.f : Battery(connected) >= 0 ? 58.f : desktopWatts > 0 ? 78.f : 0.f;
    clockWidth = clockMode == 1 ? 82.f : clockMode == 2 ? 76.f : 94.f;
    statusWidth = (duoStatus ? 172.f : std::min(282.f, std::max(226.f, screenWidth * .25f)) + powerWidth - 58) - (94 - clockWidth) +
                  kExtraWidth * float(extras.size());
    float pinned = pinnedTray.Layout(kQuickX, std::max(24.f, std::min(288.f, screenWidth - statusWidth - 280)), false);
    statusWidth += pinned;
    quickX = kQuickX + pinned;
    clockX = statusWidth - kStatusInset - clockWidth;
    extrasX = clockX - kExtraWidth * float(extras.size());
    powerX = extrasX - powerWidth;
    float statusX = screenWidth - statusWidth - 12;
    float statusLimit = displayStatus ? statusX : screenWidth;
    if (style::DockBottomLeft() && mediaSpace > 0) statusLimit = std::min(statusLimit, (screenWidth - mediaSpace) / 2 - 12);
    SplitOverflow(statusLimit);
    appsWidth = appFirst + kItem * float(items.size() + (hidden.empty() ? 0 : 1)) + kTrailing;
    // DockLayout.Compute: the apps pill is centred on the screen, kept clear of the status pill.
    float x = std::max(MinimumApps(statusLimit), std::min((screenWidth - appsWidth) / 2, statusLimit - appsWidth - 12));
    if (style::DockBottomLeft()) x = 12 + kStartSize + kStartGap;
    int height = int(kHeight * scale + .5f);
    const bool atTop = style::DockAtTop();
    int bottom = replace ? info.rcMonitor.bottom - int(kBottom * scale) : info.rcWork.bottom - int(kBottom * scale);
    style::dockLift = replace ? 0.f : float(atTop ? info.rcWork.top - info.rcMonitor.top : info.rcMonitor.bottom - info.rcWork.bottom) / (scale / style::DockZoom());
    int top = bottom - height;
    // Under the top bar or the island (their band is `dockInset` unzoomed DIPs).
    int inset = int(style::dockInset * scale / style::DockZoom() + .5f);
    if (atTop) top = (replace ? info.rcMonitor.top : info.rcWork.top) + inset + int(kBottom * scale);
    float startBefore = startDip, topBefore = topDip;
    startDip = (x - kStartGap - kStartSize) * style::DockZoom();
    topDip = float(top - info.rcMonitor.top) / (scale / style::DockZoom());
    if (laidOut && (startBefore != startDip || topBefore != topDip)) laidOut();
    auto px = [&](float dip) { return info.rcMonitor.left + int(dip * scale + .5f); };
    if (replace) {
        int band = behindDock || autoHide ? 0 : height + int(kBottom * 2 * scale);
        // The top bar's own appbar already holds its band; the island has none.
        if (band && atTop && inset && !Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["TopStatusBar"].Bool(false)) band += inset;
        // Another edge or monitor: the old band goes first.
        UINT side = atTop ? ABE_TOP : ABE_BOTTOM;
        if (appbar && (side != reservedSide || monitor != reservedMonitor)) Reserve(0);
        reservedSide = side;
        reservedMonitor = monitor;
        if (band != reservedBand) Reserve(band);
    }
    int startSize = int(kStartSize * scale + .5f);
    pillTop = top;
    startTop = top + int(2 * scale + .5f);
    if (edge) {
        int strip = std::max(2, int(2 * scale / style::DockZoom() + .5f));
        SetWindowPos(edge, HWND_TOPMOST, info.rcMonitor.left, atTop ? info.rcMonitor.top : info.rcMonitor.bottom - strip, info.rcMonitor.right - info.rcMonitor.left, strip,
                     SWP_NOACTIVATE | (away && !concealedFull && !concealedTray ? SWP_SHOWWINDOW : 0));
    }
    start.Place(px(x - kStartGap - kStartSize), top + int(2 * scale + .5f), startSize, startSize);
    apps.Place(px(x), top, int(appsWidth * scale + .5f), height);
    status.Place(px(statusX), top, int(statusWidth * scale + .5f), height);
    start.SetGlassShape(D2D1::RectF(0, 0, kStartSize, kStartSize), kStartSize / 2);
    apps.SetGlassShape(D2D1::RectF(0, 0, appsWidth, kHeight), kRadius);
    status.SetGlassShape(D2D1::RectF(0, 0, statusWidth, kHeight), kRadius);
    apps.SetInputArea(D2D1::RectF(0, 0, appsWidth, kHeight));
    start.SetInputArea(D2D1::RectF(0, 0, kStartSize, kStartSize));
    status.SetInputArea(D2D1::RectF(0, 0, statusWidth, kHeight));
    DrawStart();
    DrawStatus();
    if (presence < 1) ApplyPresence();
}

void Dock::Reserve(int heightPixels) {
    if (!displayApps) heightPixels = 0;
    // The dock's band of its display, kept clear of maximised windows like the Windows taskbar's.
    APPBARDATA data{sizeof(data)};
    data.hWnd = apps.Handle();
    data.uCallbackMessage = kAppbarMessage;
    if (heightPixels <= 0) {
        if (appbar) SHAppBarMessage(ABM_REMOVE, &data);
        appbar = false;
        reservedBand = 0;
        return;
    }
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(reservedMonitor ? reservedMonitor : Monitor(), &info);
    if (!appbar && !SHAppBarMessage(ABM_NEW, &data)) return;
    appbar = true;
    data.uEdge = reservedSide;
    data.rc = info.rcMonitor;
    auto hold = [&] {
        if (reservedSide == ABE_TOP) data.rc.bottom = data.rc.top + heightPixels;
        else if (reservedSide == ABE_LEFT) data.rc.right = data.rc.left + heightPixels;
        else if (reservedSide == ABE_RIGHT) data.rc.left = data.rc.right - heightPixels;
        else data.rc.top = data.rc.bottom - heightPixels;
    };
    hold();
    SHAppBarMessage(ABM_QUERYPOS, &data);
    hold();
    SHAppBarMessage(ABM_SETPOS, &data);
    reservedBand = heightPixels;
}

bool Dock::SearchContains(POINT screen) const {
    if (Origin() != this) return Origin()->SearchContains(screen);
    RECT box;
    if (!(searchButton || style::dexStyle) || !GetWindowRect(apps.Handle(), &box)) return false;
    float s = apps.Scale();
    RECT button = AppColumn(kSearchX, kSearchWidth);
    if (style::dexStyle) {
        D2D1_RECT_F pill = DexSlot(kSearchSlot);
        button.left = box.left + LONG(pill.left * s);
        button.right = box.left + LONG(pill.right * s);
    }
    return PtInRect(&button, screen);
}

bool Dock::StatusContains(POINT screen) const {
    if (Origin() != this) return Origin()->StatusContains(screen);
    RECT box;
    return displayStatus && status.Visible() && GetWindowRect(status.Handle(), &box) && PtInRect(&box, screen);
}

bool Dock::PlanBud(DockPart part, const void* holder, Bud& bud) {
    if (Origin() != this) return Origin()->PlanBud(part, holder, bud);
    if (style::dexStyle) return false;
    if (concealedFull || concealedTray || part == DockPart::None || (part == DockPart::Search && !searchButton)) return false;
    Surface& piece = part == DockPart::Start ? start : part == DockPart::Search ? apps : status;
    if (!piece.Visible()) return false;
    RECT box;
    GetWindowRect(piece.Handle(), &box);
    float s = piece.Scale();
    auto column = [&](float x, float width, float pad) {
        if (style::DockVertical())
            return RECT{box.left, box.top + LONG((x - pad) * s + .5f), box.right, box.top + LONG((x + width + pad) * s + .5f)};
        return RECT{box.left + LONG((x - pad) * s + .5f), box.top, box.left + LONG((x + width + pad) * s + .5f), box.bottom};
    };
    // C# PlanPiece: a part of the status capsule is as tall as the capsule, 4 wider on each side.
    if (part == DockPart::Start) bud.source = box;
    else if (part == DockPart::Search) bud.source = column(kSearchX, kSearchWidth, 0);
    else if (part == DockPart::Quick) bud.source = column(quickX, powerX - quickX, 4);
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
    state.level = Battery(connected);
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
    if (!chargeAnimation || !motion_enabled || style::dexStyle || !status.Visible())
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
        charging += seconds;
        bool running = ChargeAt(charging, charge);
        if (!running) charging = -1;
        DrawStatus();
        return running;
    });
}

bool Dock::BarRect(RECT& box) const {
    return !concealedFull && !concealedTray && status.Visible() && GetWindowRect(status.Handle(), &box);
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
        start.SetBackdropOpacity(0);
        DrawStart();
    } else if (part == DockPart::Search) {
        DrawApps();
    } else {
        // The capsule gives up the part's width from its own side.
        float width = part == DockPart::Quick ? powerX - quickX : clockWidth;
        float gap = std::min(statusWidth * .7f, width) * takenK;
        float left = part == DockPart::Quick ? gap : 0;
        status.SetGlassShape(style::DockVertical() ? D2D1::RectF(0, left, kHeight, part == DockPart::Quick ? statusWidth : statusWidth - gap) :
                            D2D1::RectF(left, 0, part == DockPart::Quick ? statusWidth : statusWidth - gap, kHeight), kRadius);
        DrawStatus();
    }
}

void Dock::ReleaseTaken(const void* holder) {
    if (taken == DockPart::None || takenBy != holder) return;
    DockPart was = taken;
    taken = DockPart::None;
    takenBy = nullptr;
    takenK = 0;
    if (was == DockPart::Start) {
        start.SetBackdropOpacity(1);
        DrawStart();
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
    if (style::dexStyle) {
        // The start and app list keys are the bar's own toggles, not presses outside their panels.
        if (!GetWindowRect(apps.Handle(), &box)) return false;
        float s = apps.Scale();
        RECT keys{box.left + LONG(DexSlot(kDexAppsSlot).left * s), box.top, box.left + LONG(DexSlot(kDexAppsSlot).right * s), box.bottom};
        return PtInRect(&keys, screen);
    }
    return GetWindowRect(start.Handle(), &box) && PtInRect(&box, screen);
}

void Dock::DrawStart() {
    if (!displayApps) return;
    start.Draw([&](ID2D1DeviceContext* context) {
        if (taken == DockPart::Start) return;
        inkDark = darkInk[0];
        Plate(context, D2D1::RectF(0, 0, kStartSize, kStartSize));
        // The C# start piece: Glyph "apps" (3x3 dots) at 23; the whole button grows to 1.09 under the pointer and the
        // glyph has its own Motion.Dock press (the glass itself does not scale here: WPF scaled only the button's content).
        float grow = startGrow.value * startPress.cell.scale.value;
        float size = 23 * grow * startPress.Scale();
        D2D1_COLOR_F ink = Ink(startPress.cell.opacity.value);
        if (systemStart) ink = D2D1::ColorF(0x1975DD, startPress.cell.opacity.value);
        glyphs::Draw(context, systemStart ? "windows-start" : "apps", ink, D2D1::Point2F(kStartSize / 2, kStartSize / 2 + startPress.lift * grow), size);
    });
}

float Dock::ItemX(size_t index) const {
    bool unpinned = index < items.size() && !items[index].pinned;
    return appFirst + pitch * float(index) + (unpinned ? groupGap : 0);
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
    return Lower(items[index].pin.key);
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

void Dock::DrawApps() {
    if (!displayApps) return;
    float scale = apps.Scale();
    apps.Draw([&](ID2D1DeviceContext* context) {
        inkDark = darkInk[1];
        const bool dex = style::dexStyle;
        if (dex) DrawDexBar(context);
        else Plate(context, AppRect(D2D1::RectF(0, 0, appsWidth, kHeight)));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        // Search: Glyph "dock-search" 22 in a 42x42 button at (10, 1).
        const DockPress* search = PressOf(kSearchSlot);
        float searchCell = search ? search->cell.scale.value : 1.f;
        if (!dex && searchButton && taken != DockPart::Search)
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
            float divider = appFirst + pitch * float(pinned) + (dex ? 10 : kDividerGap);
            context->FillRoundedRectangle(D2D1::RoundedRect(AppRect(D2D1::RectF(divider, 10, divider + 1, 34)), .5f, .5f), brush.Get());
        }
        // The Dex bar is 2 shorter and its icons are 27.
        const float iconSize = dex ? 28.f : kIcon;
        D2D1_MATRIX_3X2_F unshifted;
        context->GetTransform(&unshifted);
        if (dex) context->SetTransform(D2D1::Matrix3x2F::Translation(0, -1) * unshifted);
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            // While an app is dragged the others slide to their new places and its own is dimmed to 28 %.
            float x = ItemX(i) + SlideOf(item.pin.key);
            float centre = x + pitch / 2;
            bool dragged = !dragKey.empty() && item.pin.key == dragKey;
            // The icon grows from its centre under the pointer and bounces on a click (Motion.Dock).
            const DockPress* motion = PressOf(int(i));
            // The whole cell (icon and dot) also scales about its centre (x + 23, 22) and fades with Motion.Button.
            float cell = motion ? motion->cell.scale.value : 1.f, fade = (motion ? motion->cell.opacity.value : 1.f) * (dragged ? .28f : 1.f);
            float baseline = dex ? 21.f : 22.f;
            float icon = iconSize * cell * (motion ? motion->Scale() : 1.f);
            float middle = baseline + ((dex ? 21.f : 20.f) + (motion ? motion->lift : 0) - baseline) * cell;
            D2D1_RECT_F box = AppRect(D2D1::RectF(centre - icon / 2, middle - icon / 2, centre + icon / 2, middle + icon / 2));
            if (auto* bitmap = Icons::Get(context, DockIconSource(item.pin), int(kIcon * kHoverScale * scale + .5f), item.pin.Identity())) {
                context->DrawBitmap(bitmap, box, fade, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            } else {
                brush->SetColor(Ink(.3f * fade));
                if (auto blank = Squircle(box, 9)) context->FillGeometry(blank.Get(), brush.Get());
                brush->SetColor(Ink());
            }
            if (runningDots && !item.windows.empty()) {
                bool front = std::find(item.windows.begin(), item.windows.end(), foreground) != item.windows.end();
                float width = (front ? 12 : 4) * cell, dotY = (dex ? 21.f : 22.f) + (dex ? 16.f : 17.f) * cell, half = 2 * cell;
                brush->SetColor(Ink((front ? 1.f : .55f) * fade));
                D2D1_ROUNDED_RECT dot{AppRect(D2D1::RectF(centre - width / 2, dotY - half, centre + width / 2, dotY + half)), half, half};
                context->FillRoundedRectangle(dot, brush.Get());
                brush->SetColor(Ink());
            }
        }
        context->SetTransform(unshifted);
        // The "more" key: three dots (Glyph "more" 23), grown and faded as the app buttons.
        if (!dex && !hidden.empty()) {
            const DockPress* more = PressOf(kMoreSlot);
            float size = 23 / 24.f * (more ? more->cell.scale.value * more->Scale() : 1.f);
            brush->SetColor(Ink(more ? more->cell.opacity.value : 1.f));
            for (int dot = -1; dot <= 1; ++dot)
                context->FillEllipse(D2D1::Ellipse(AppPoint(moreX + kItem / 2 + dot * 7 * size, kHeight / 2), 1.5f * size, 1.5f * size), brush.Get());
        }
    });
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

// LiquidReadability.Sample: the mean luminance of the area shrunk to 8x8 (HALFTONE StretchBlt from the screen).
static double SampleLuminance(RECT area) {
    constexpr int kGrid = 8;
    if (area.right - area.left < 4 || area.bottom - area.top < 2) return -1;
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, kGrid, kGrid);
    HGDIOBJ old = SelectObject(memory, bitmap);
    double total = 0;
    int count = 0;
    SetStretchBltMode(memory, HALFTONE);
    if (StretchBlt(memory, 0, 0, kGrid, kGrid, screen, area.left, area.top, area.right - area.left, area.bottom - area.top, SRCCOPY)) {
        for (int y = 0; y < kGrid; ++y)
            for (int x = 0; x < kGrid; ++x) {
                COLORREF pixel = GetPixel(memory, x, y);
                total += (.2126 * GetRValue(pixel) + .7152 * GetGValue(pixel) + .0722 * GetBValue(pixel)) / 255.0;
                ++count;
            }
    }
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return count == 0 ? -1 : total / count;
}

void Dock::SampleInk() {
    // DockAdaptiveInk.RefreshInk: every second on AC, two on battery, read off the interface thread.
    SetTimer(status.Handle(), kInkTimer, OnBattery() ? 2000 : 1000, nullptr);
    if (inkBusy) return;
    // A solid or picture background keeps Glass95.DockForeground (DockAdaptiveInk is off).
    if (dock_look::Mode() == dock_look::Solid || dock_look::Mode() == dock_look::Picture) return;
    std::array<RECT, 3> areas{};
    HWND windows[3] = {start.Handle(), apps.Handle(), status.Handle()};
    for (int i = 0; i < 3; ++i)
        if (!IsWindowVisible(windows[i]) || !GetWindowRect(windows[i], &areas[i])) areas[i] = RECT{};
    inkBusy = true;
    HWND target = status.Handle();
    std::thread([areas, target] {
        auto* values = new std::array<double, 3>;
        for (int i = 0; i < 3; ++i) (*values)[i] = SampleLuminance(areas[i]);
        if (!PostMessageW(target, kInkMessage, 0, reinterpret_cast<LPARAM>(values))) delete values;
    }).detach();
}

void Dock::UseInk(const double* values) {
    inkBusy = false;
    for (int piece = 0; piece < 3; ++piece) {
        double sampled = values[piece];
        if (sampled < 0) continue;
        // The screen there is the picture behind plus the glass tint (30 % of a dark or pale tint): take it back out.
        double coverage = dock_look::Mode() == dock_look::IconsOnly ? 0 : .3, own = style::DockDark() ? .1 : .9;
        double behind = std::clamp((sampled - coverage * own) / (1 - coverage), 0.0, 1.0);
        bool wasLight = !darkInk[piece];
        // Two thresholds, so a value near the middle cannot make the text flip back and forth.
        bool light = inkKnown[piece] ? (wasLight ? behind < .60 : behind < .50) : behind < .55;
        bool changed = light != wasLight;
        inkKnown[piece] = true;
        if (!changed) continue;
        darkInk[piece] = !light;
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
        inkDark = darkInk[2];
        bool quickTaken = taken == DockPart::Quick, clockTaken = taken == DockPart::Clock;
        float gap = quickTaken || clockTaken ? std::min(statusWidth * .7f, quickTaken ? powerX - quickX : clockWidth) * takenK : 0;
        Plate(context, D2D1::RectF(quickTaken ? gap : 0, 0, statusWidth - (clockTaken ? gap : 0), kHeight));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        // Each button scales about its centre and fades with Motion.Button while the pointer is on it.
        auto part = [&](int index, float centreX, const std::function<void()>& body) {
            const ButtonPress& press = statusPress[index];
            if (press.AtRest()) {
                body();
                return;
            }
            D2D1_MATRIX_3X2_F outer;
            context->GetTransform(&outer);
            float s = press.scale.value;
            context->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(centreX, kHeight / 2)) * outer);
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                      D2D1::IdentityMatrix(), press.opacity.value),
                               nullptr);
            body();
            context->PopLayer();
            context->SetTransform(outer);
        };
        // Tray: Glyph "up" 15, centred in its 32 column.
        // The tray key moves over as the quick settings column goes.
        float trayX = kTrayX + (quickTaken ? gap : 0);
        part(kTray, trayX + kTrayWidth / 2,
             [&] { glyphs::Draw(context, "up", Ink(), D2D1::Point2F(trayX + kTrayWidth / 2, kHeight / 2), 15); });
        pinnedTray.Draw(context, Ink(), quickTaken ? gap : 0);
        // Quick settings: Wi-Fi 22 (margin 2 | 10) and volume 19 side by side, centred in the column.
        float quickWidth = powerX - quickX, group = 2 + 22 + 10 + 19, left = quickX + (quickWidth - group) / 2;
        if (!quickTaken) part(kQuick, quickX + quickWidth / 2, [&] {
        if (duoStatus) {
            DrawDuo(context, quickX + quickWidth / 2);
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
        });
        bool connected = false;
        int battery = Battery(connected);
        if (powerWidth > 0 && !duoStatus) {
            float cx = powerX + powerWidth / 2, half = battery < 0 ? 35.f : 26.f;
            part(kPower, cx, [&] {
                DrawBattery(context, D2D1::RectF(cx - half, kHeight / 2 - 11.5f, cx + half, kHeight / 2 + 11.5f), battery, connected,
                            charging >= 0 ? &charge : nullptr);
            });
        }
        // The shortcuts: Glyph 17 in a 24x24 button each (show desktop among them).
        for (size_t i = 0; i < extras.size(); ++i) {
            float cx = extrasX + kExtraWidth * (float(i) + .5f);
            part(kExtra + int(i), cx, [&] { glyphs::Draw(context, ShortcutGlyph(extras[i]), Ink(), D2D1::Point2F(cx, kHeight / 2), 17); });
        }
        // Clock (DockClock, time and date): the time 12.5 semibold over the date 10.5, centred together.
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t time[32] = L"", date[32] = L"";
        GetTimeFormatEx(loc::Locale(), 0, &now, this->seconds ? L"tt h:mm:ss" : L"tt h:mm", time, ARRAYSIZE(time));
        GetDateFormatEx(loc::Locale(), 0, &now, L"yyyy-MM-dd", date, ARRAYSIZE(date), nullptr);
        // DockClockMode: time over date, the time alone or the date alone.
        std::wstring text = clockMode == 1 ? std::wstring(time) : clockMode == 2 ? std::wstring(date) : std::wstring(time) + L"\n" + date;
        Com<IDWriteTextLayout> layout;
        auto* base = Text::Message(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        if (base && SUCCEEDED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), base, clockWidth,
                                                                             kHeight, layout.Put()))) {
            if (clockMode != 1) {
                DWRITE_TEXT_RANGE second{clockMode == 2 ? 0u : UINT32(wcslen(time) + 1), UINT32(wcslen(date))};
                layout->SetFontSize(10.5f, second);
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_NORMAL, second);
            }
            if (!clockTaken) part(kClock, clockX + clockWidth / 2, [&] { context->DrawTextLayout(D2D1::Point2F(clockX, 0), layout.Get(), brush.Get()); });
        }
        // The notification badge (DockHost.noticeDot): a red #EF4C4C dot 15 across (20 for "9+") at the clock'"'"'s top right,
        // 2 down, with the count in bold 9 white; hidden while the notification centre is open.
        if (noticeBadge && noticeCount > 0 && !clockTaken) {
            std::wstring count = noticeCount > 9 ? L"9+" : std::to_wstring(noticeCount);
            float w = noticeCount > 9 ? 20.f : 15.f;
            D2D1_RECT_F dot = D2D1::RectF(clockX + clockWidth - w, 2, clockX + clockWidth, 17);
            Com<ID2D1SolidColorBrush> red;
            context->CreateSolidColorBrush(D2D1::ColorF(0xEF / 255.f, 0x4C / 255.f, 0x4C / 255.f), red.Put());
            context->FillRoundedRectangle(D2D1::RoundedRect(dot, 7.5f, 7.5f), red.Get());
            red->SetColor(D2D1::ColorF(1, 1, 1));
            draw::Label(context, count, 9, DWRITE_FONT_WEIGHT_BOLD, Align::Center, dot, D2D1::ColorF(1, 1, 1), false);
        }
    });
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
    UINT wait = 1000 - now.wMilliseconds + 15 + (seconds ? 0 : (59 - std::min<int>(now.wSecond, 59)) * 1000);
    SetTimer(status.Handle(), kClockTimer, wait, nullptr);
}

int Dock::HitItem(int x) const {
    float dip = float(x) / apps.Scale();
    if (style::dexStyle) {
        int slot = HitDex(dip);
        if (slot != -1) return slot;
    }
    if (!style::dexStyle && searchButton && dip >= kSearchX && dip < kSearchX + kSearchWidth) return kSearchSlot;
    if (!style::dexStyle && desktopsButton && dip >= desktopsX && dip < desktopsX + kSearchWidth) return kDesktopsSlot;
    for (size_t i = 0; i < items.size(); ++i) {
        float left = ItemX(i);
        if (dip >= left && dip < left + pitch) return int(i);
    }
    if (!style::dexStyle && !hidden.empty() && dip >= moreX && dip < moreX + kItem) return kMoreSlot;
    return -1;
}

int Dock::HitStatus(int x) const {
    if (!displayStatus) return -1;
    float dip = float(x) / status.Scale();
    if (style::DockVertical()) return SideStatusHit(dip);
    if (dip < kTrayX || dip >= clockX + clockWidth) return -1;
    if (dip < kQuickX) return kTray;
    if (dip < quickX) return -1;
    if (dip < powerX) return kQuick;
    if (dip < extrasX) return kPower;
    if (dip < clockX) return kExtra + std::min(int((dip - extrasX) / kExtraWidth), int(extras.size()) - 1);
    return kClock;
}

void Dock::Conceal(bool fullscreen, bool tray) {
    if (tray != concealedTray && trayMirror) trayMirror(tray);
    bool was = concealedFull || concealedTray;
    concealedFull = fullscreen;
    concealedTray = tray;
    bool now = concealedFull || concealedTray;
    if (was == now) return;
    if (now) {
        previews.Close();
        if (overflow) overflow->Close();
        HideTip();
        start.Hide();
        apps.Hide();
        status.Hide();
        if (edge) ShowWindow(edge, SW_HIDE);
    } else if (autoHide && away) {
        if (edge) ShowWindow(edge, SW_SHOWNOACTIVATE);
    } else {
        if (displayApps) apps.Show();
        ShowSides();
        if (autoHide) Reveal();
    }
}

void Dock::ClickStatus(int part) {
    if (part == kTray && trayAction) {
        trayAction();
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
    if (part >= kExtra && part - kExtra < int(extras.size())) {
        const std::wstring& key = extras[size_t(part - kExtra)];
        // ShellController.ShowDesktop toggles the desktop like Win+D.
        if (key == L"desktop") SendWinKey('D');
        else if (key == L"cast") SendWinKey('K');
        else if (key == L"capture") ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL);
        else if (key == L"manager") ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        else if (key == L"touch-keyboard") ShellExecuteW(nullptr, L"open", L"C:\\Program Files\\Common Files\\microsoft shared\\ink\\TabTip.exe", nullptr, nullptr, SW_SHOWNORMAL);
        else if (shortcut) shortcut(key);
    }
    // Tray, quick settings and the notification centre come with their native panels.
}

void Dock::PreviewHover() {
    HideTip();
    KillTimer(apps.Handle(), kTipTimer);
    if (hover >= 0 && hover < int(items.size()) && items[size_t(hover)].windows.empty()) SetTimer(apps.Handle(), kTipTimer, 400, nullptr);
    if (hover < 0 || hover >= int(items.size())) {
        previews.Leave();
        return;
    }
    // The button in screen pixels: the apps pill's window and the item's column.
    RECT button = AppColumn(ItemX(size_t(hover)), pitch);
    const Item& item = items[size_t(hover)];
    previews.Enter(item.pin.key, item.pin.name, item.windows, button);
}

void Dock::ShowTip() {
    if (hover < 0 || hover >= int(items.size())) return;
    if (!tip) {
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
        InitCommonControlsEx(&controls);
        tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, apps.Handle(), nullptr,
                              GetModuleHandleW(nullptr), nullptr);
        if (!tip) return;
        TOOLINFOW tool{sizeof(tool)};
        tool.uFlags = TTF_TRACK | TTF_ABSOLUTE;
        tool.hwnd = apps.Handle();
        tool.lpszText = const_cast<wchar_t*>(L"");
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    static std::wstring text;
    text = items[size_t(hover)].pin.name;
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = apps.Handle();
    tool.lpszText = text.data();
    SendMessageW(tip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
    // Above the pointer (the dock is at the screen's foot, so the tooltip flips over the pointer as WPF's does), or
    // below it when the dock is at the top.
    POINT cursor;
    input::PointerPosition(&cursor);
    SendMessageW(tip, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&tool));
    RECT box;
    GetWindowRect(tip, &box);
    int x = cursor.x - (box.right - box.left) / 2, y = style::DockAtTop() ? cursor.y + 20 : cursor.y - (box.bottom - box.top) - 8;
    SendMessageW(tip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
}

void Dock::HideTip() {
    if (!tip) return;
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = apps.Handle();
    SendMessageW(tip, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&tool));
}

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

void Dock::AppMenu(Item item) {
    // WindowPicker.Menu (dock: no window list, no administrator entry): open anew, the Start and dock pins, Task
    // Manager, and "창 닫기" while it has windows. The pins change the C# data files, so they are available only while
    // the C# app is not running (shell/DataStore).
    data::AppRef ref{item.pin.key, item.pin.name, item.pin.appId, item.pin.target, item.pin.executable};
    if (!item.pinned) {
        // A running app's item carries its window title: the stored name is the app's (the catalog's, else the
        // program's description, else its file name).
        auto names = LoadCatalogNames();
        auto found = names.find(Lower(item.pin.appId.empty() ? item.pin.executable : item.pin.appId));
        if (found != names.end()) ref.name = found->second;
        else if (!item.pin.executable.empty()) ref.name = ProgramName(item.pin.executable);
    }
    bool onStart = data::StartPinned(ref), writable = data::Writable();
    std::vector<GlassMenuItem> entries = {{1, L"새로 열기", "window"},
                                          {2, onStart ? L"시작 화면에서 고정 해제" : L"시작 화면에 고정", "pin", writable},
                                          {3, item.pinned ? L"독에서 고정 해제" : L"독에 고정", "pin", writable},
                                          {4, L"작업 관리자 열기", "window"}};
    if (!item.windows.empty()) entries.push_back({5, L"창 닫기", "close"});
    POINT at;
    input::PointerPosition(&at);
    menuOpen = true;
    int choice = glass_menu::Run(entries, at);
    menuOpen = false;
    if (choice == 1) {
        Log("dock", "open anew " + Narrow(item.pin.name));
        LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
    } else if (choice == 2) {
        data::SetStartPinned(ref, !onStart);
    } else if (choice == 3) {
        if (data::SetDockPinned(ref, !item.pinned)) ReloadPins();
    } else if (choice == 4) {
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (choice == 5) {
        for (HWND window : item.windows)
            if (IsWindow(window)) admin::Close(window);
    }
}

void Dock::Click(int index) {
    Select();
    if (index == kDexStartSlot) {
        if (startAction) startAction();
        else SendWinKey(0);
        return;
    }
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

RECT Dock::IconOnScreen(const Item& item) const {
    // Its place in the row; an app kept in the overflow comes out of the "more" key.
    float x = moreX;
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].pin.key == item.pin.key) x = ItemX(i);
    D2D1_POINT_2F centre = AppPoint(x + pitch / 2, kHeight / 2);
    RECT box{};
    GetWindowRect(apps.Handle(), &box);
    float s = apps.Scale();
    LONG cx = box.left + LONG(centre.x * s), cy = box.top + LONG(centre.y * s), half = LONG(kIcon / 2 * s);
    return RECT{cx - half, cy - half, cx + half, cy + half};
}

void Dock::ClickItem(Item item) {
    if (item.windows.empty()) {
        // An app takes a moment to show its first window; a second press in that time must not start it twice.
        ULONGLONG now = GetTickCount64();
        auto started = launching.find(item.pin.key);
        if (started != launching.end() && now - started->second < 6000) return;
        launching[item.pin.key] = now;
        Log("dock", "launch " + Narrow(item.pin.name));
        if (openingApp) openingApp(item.pin, IconOnScreen(item), nullptr, nullptr);
        LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
        return;
    }
    launching.erase(item.pin.key);
    // The window in front right now, not the one seen at the last refresh: shell notices can arrive late.
    HWND now = GetForegroundWindow();
    auto front = std::find(item.windows.begin(), item.windows.end(), now);
    Log("dock", "click " + Narrow(item.pin.name) + " windows=" + std::to_string(item.windows.size()) +
                    (front != item.windows.end() ? " (in front)" : ""));
    if (front != item.windows.end()) {
        if (item.windows.size() == 1) {
            if (!admin::Minimize(*front)) ShowWindowAsync(*front, SW_MINIMIZE);
        } else {
            // Several windows: each click brings the next one forward.
            ++front;
            ActivateWindow(front == item.windows.end() ? item.windows.front() : *front);
        }
    } else {
        HWND window = item.windows.front();
        bool arrives = IsIconic(window) && openingApp && !(flightHolds && flightHolds(window));
        if (!arrives || !openingApp(item.pin, IconOnScreen(item), window, [window] { ActivateWindow(window); })) ActivateWindow(window);
    }
}

bool Dock::AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == shellHook) {
        // Window created, destroyed, activated or retitled: refresh once, after the burst.
        PostMessageW(apps.Handle(), kRefreshMessage, 0, 0);
        return false;
    }
    switch (message) {
    case WM_APP + 150: {
        MSG pending;
        while (PeekMessageW(&pending, apps.Handle(), WM_APP + 150, WM_APP + 150, PM_REMOVE)) {}
        SetTimer(apps.Handle(), 7, 120, nullptr);
        return true;
    }
    case WM_HOTKEY:
        DragEnd(false);
        return true;
    case WM_CAPTURECHANGED:
        if (!dragKey.empty() && reinterpret_cast<HWND>(l) != apps.Handle()) DragEnd(false);
        return false;
    case WM_TIMER:
        if (w == 7) {
            KillTimer(apps.Handle(), 7);
            Refresh();
            return true;
        }
        if (w == kAutoHideTimer) {
            CheckAutoHide();
            return true;
        }
        if (w == kMoreTimer) {
            KillTimer(apps.Handle(), kMoreTimer);
            if (hover == kMoreSlot && !(overflow && overflow->Visible())) ToggleOverflow();
            return true;
        }
        if (w == kTipTimer) {
            KillTimer(apps.Handle(), kTipTimer);
            ShowTip();
            return true;
        }
        if (w == 0x6175) {  // kPlaceTimer (DockDrag.cpp): waiting for a dropped app's window.
            PlaceWindow(pendingDrop.key);
            return true;
        }
        return false;
    case kRefreshMessage: {
        MSG pending;
        while (PeekMessageW(&pending, apps.Handle(), kRefreshMessage, kRefreshMessage, PM_REMOVE)) {}
        Refresh();
        return true;
    }
    case WM_MOUSEMOVE: {
        if (!dragKey.empty()) {
            DragMove();
            return true;
        }
        if (pressed >= 0 && (w & MK_LBUTTON) && DragStart(GET_X_LPARAM(l), GET_Y_LPARAM(l))) {
            DragMove();
            return true;
        }
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, apps.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitItem(Along(l));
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
    case WM_LBUTTONDOWN:
        previews.Close();
        KillTimer(apps.Handle(), kTipTimer);
        HideTip();
        pressed = HitItem(Along(l));
        dragOrigin = POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (pressed != -1) {
            SetCapture(apps.Handle());
            presses[PressKey(pressed)].Down();
            AnimateApps();
        }
        result = 0;
        return true;
    case WM_LBUTTONUP: {
        if (!dragKey.empty()) {
            DragEnd(true);
            result = 0;
            return true;
        }
        int was = pressed;
        pressed = -1;
        if (GetCapture() == apps.Handle()) ReleaseCapture();
        int at = HitItem(Along(l));
        if (was != -1) {
            // Released on the same button: the click bounce; released elsewhere: back to rest or hover.
            presses[PressKey(was)].Up(was == hover, at == was);
            AnimateApps();
        }
        if (at != -1 && at == was) Click(at);
        result = 0;
        return true;
    }
    case WM_RBUTTONUP: {
        previews.Close();
        KillTimer(apps.Handle(), kTipTimer);
        HideTip();
        int at = HitItem(Along(l));
        if (at >= 0 && at < int(items.size())) AppMenu(items[at]);
        result = 0;
        return true;
    }
    case kAppbarMessage:
        if (w == ABN_POSCHANGED) {
            Layout();
            DrawApps();
        }
        if (w == ABN_FULLSCREENAPP) {
            Conceal(l != 0, concealedTray);
            if (fullscreenChanged) fullscreenChanged(l != 0);
        }
        return true;
    case WM_DISPLAYCHANGE:
        Layout();
        DrawApps();
        return false;
    case WM_CLOSE:
        PostQuitMessage(0);
        return true;
    default:
        return false;
    }
}

bool Dock::StartMessage(UINT message, WPARAM, LPARAM l, LRESULT&) {
    if (message == WM_LBUTTONDOWN) Select();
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
        bool was = startDown;
        startDown = false;
        if (GetCapture() == start.Handle()) ReleaseCapture();
        if (!was) return true;
        RECT client;
        GetClientRect(start.Handle(), &client);
        bool inside = PtInRect(&client, POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        startPress.Up(inside, true);
        AnimateStart();
        if (!inside)
            return true;
        if (startAction) {
            startAction();
            return true;
        }
        INPUT keys[2]{};
        keys[0].type = keys[1].type = INPUT_KEYBOARD;
        keys[0].ki.wVk = keys[1].ki.wVk = VK_LWIN;
        keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, keys, sizeof(INPUT));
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

bool Dock::StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    if (message == PinnedTraySource::kChanged) {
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
    if (takenK == 0 && pinnedTray.Message(message, l, status.Scale()))
        return true;
    if (message == WM_LBUTTONDOWN) Select();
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
        if (w == kClockTimer) {
            DrawStatus();
            ScheduleClock();
        } else if (w == kWifiTimer) {
            ReadWifi();
            DrawStatus();
        } else if (w == kInkTimer) {
            SampleInk();
        }
        return true;
    case WM_MOUSEMOVE: {
        if (!statusTracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, status.Handle(), 0};
            TrackMouseEvent(&track);
            statusTracking = true;
        }
        int next = HitStatus(Along(l));
        if (next != statusHover) {
            if (statusHover >= 0) statusPress[statusHover].Leave();
            statusHover = next;
            if (statusHover >= 0) statusPress[statusHover].Enter();
            AnimateStatus();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        statusTracking = false;
        if (statusHover >= 0) {
            statusPress[statusHover].Leave();
            statusHover = -1;
            AnimateStatus();
        }
        return true;
    case WM_LBUTTONDOWN:
        statusDown = HitStatus(Along(l));
        if (statusDown >= 0) {
            SetCapture(status.Handle());
            statusPress[statusDown].Down();
            AnimateStatus();
        }
        return true;
    case WM_LBUTTONUP: {
        int was = statusDown, at = HitStatus(Along(l));
        RECT client;
        GetClientRect(status.Handle(), &client);
        if (!PtInRect(&client, POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}))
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
    case kInkMessage: {
        std::unique_ptr<std::array<double, 3>> values(reinterpret_cast<std::array<double, 3>*>(l));
        UseInk(values->data());
        return true;
    }
    case AudioWatcher::kVolumeMessage:
        volume = int(w);
        muted = l != 0;
        DrawStatus();
        return true;
    case AudioWatcher::kDeviceMessage:
        audio->Rebind();
        return true;
    case WifiWatcher::kWifiMessage: {
        MSG pending;
        while (PeekMessageW(&pending, status.Handle(), WifiWatcher::kWifiMessage, WifiWatcher::kWifiMessage, PM_REMOVE)) {}
        ReadWifi();
        DrawStatus();
        return true;
    }
    case WM_POWERBROADCAST:
        {
            // The charger came: BatteryAnimation.
            bool connected = false;
            int level = Battery(connected);
            if (level >= 0 && connectedBefore == 0 && connected) {
                PlayCharge();
                sound::PlayChosen("ChargeSoundEnabled", "ChargeSoundFile");
            }
            if (level >= 0) connectedBefore = connected ? 1 : 0;
        }
        DrawStatus();
        return false;
    default:
        return false;
    }
}

}  // namespace otb

namespace otb {

void Dock::ReadSettings() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // Glass95.DockForeground until the backdrop is read: dark words on the pale dock, white on the dark one.
    style::Reload();
    for (int piece = 0; piece < 3; ++piece) {
        inkKnown[piece] = false;
        darkInk[piece] = dock_look::Mode() != dock_look::IconsOnly && (style::Fluid() ? style::Day() : !style::DockDark());
    }
    hoverGrow = settings["Hover"].Bool(true);
    runningDots = settings["RunningDots"].Bool(true);
    seconds = settings["Seconds"].Bool(true);
    noticeBadge = settings["NotificationBadge"].Bool(true);
    chargeAnimation = settings["ChargeAnimation"].Bool(true);
    windowDrop = settings["DockWindowDrop"].Bool(true);
    duoStatus = settings["DuoStatusIcon"].Bool(false);
    duoPhase = -1;
    searchButton = settings["DockSearchButton"].Bool(true);
    desktopsButton = settings["DockDesktopsButton"].Bool(true);
    behindDock = settings["MaximizedBehindDock"].Bool(false);
    systemStart = settings["NativeStartButton"].Bool(false);
    MONITORINFO display{sizeof(display)};
    localWindowsOnly = settings["SecondaryDockOpenWindowsOnly"].Bool(false) && GetMonitorInfoW(Monitor(), &display) &&
                       !(display.dwFlags & MONITORINFOF_PRIMARY);
    clockMode = std::clamp(int(settings["DockClockMode"].Number(0)), 0, 2);
    // DockStatusItems.Clean: known keys, once each, four at most.
    extras.clear();
    for (const auto& entry : settings["DockStatusItems"].Items()) {
        std::wstring key = entry.String();
        if (extras.size() < 4 && ShortcutGlyph(key) && std::find(extras.begin(), extras.end(), key) == extras.end()) extras.push_back(key);
    }
    style::Reload();
    if (connectedBefore < 0) {
        bool connected = false;
        if (Battery(connected) >= 0) connectedBefore = connected ? 1 : 0;
    }
}

void Dock::SetDisplayParts(bool showApps, bool showStatus) {
    if (displayApps == showApps && displayStatus == showStatus) return;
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
}

void Dock::SetNoticeCount(int count) {
    if (count == noticeCount) return;
    noticeCount = count;
    DrawStatus();
    if (noticeMirror) noticeMirror(count);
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
        box.left += LONG(kTrayX * scale);
        box.right = box.left + LONG(kTrayWidth * scale);
    }
    return box;
}

}  // namespace otb
