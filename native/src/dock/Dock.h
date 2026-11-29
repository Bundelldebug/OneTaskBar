#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "dock/WindowPreview.h"
#include "gfx/Surface.h"
#include "launcher/FluidUnfold.h"
#include "shell/AppWindows.h"
#include "shell/Pins.h"
#include "system/WifiWatcher.h"
#include "ui/BatteryPill.h"
#include "ui/Motion.h"

namespace otb {

class AudioWatcher;

// The apps pill's slots (DIPs): the first item, the step, and the extra gap before apps that are not pinned.
constexpr float kAppFirst = 52, kAppPitch = 46, kAppGroupGap = 12;
constexpr UINT_PTR kTipTimer = 4;
// The parts of the dock a Fluid panel comes out of (C# DockHost.PlanFor): the start piece, the search button, the
// status pill's quick settings column and its clock.
enum class DockPart { None, Start, Search, Quick, Clock };
// The shell picture of a dock app.
std::wstring DockIconSource(const Pin& pin);

// The native dock, in the One UI 9.5 Windows style: a start piece, a pill of pinned and running apps and a status
// pill (volume, battery, clock), each a squircle of live blur along the bottom of the primary display.
// Preview mode floats it just above the C# dock's reserved band so both can run; replace mode reserves the bottom
// band itself as an appbar.
class Dock {
public:
    explicit Dock(bool replace);
    ~Dock();

    // For probes: the current items and the apps pill's window.
    struct Item {
        Pin pin;
        std::vector<HWND> windows;
        bool pinned = true;
        unsigned long long started = 0;  // earliest process start of its windows
    };
    const std::vector<Item>& Items() const { return items; }
    HWND AppsWindow() const { return apps.Handle(); }
    // --panel-probe on a data copy: shows the row as while dragging app `from` onto app `to` (no input, nothing saved);
    // negative ends it.
    void ProbeDrag(int from, int to);
    void Refresh();
    // The dock pins were changed (a menu): read them again.
    void ReloadPins();
    // What the start piece does (the native Start menu); without it the piece opens the Windows Start menu.
    void SetStartAction(std::function<void()> action) { startAction = std::move(action); }
    bool StartContains(POINT screen) const;
    // What the search button does (the native search); without it the button opens Windows search.
    void SetSearchAction(std::function<void()> action) { searchAction = std::move(action); }
    bool SearchContains(POINT screen) const;
    // What the status pill's quick settings and battery parts open (the native quick settings).
    void SetQuickAction(std::function<void()> action) { quickAction = std::move(action); }
    // The clock opens the notification centre (DockStatusItems "clock" -> ToggleNotifications).
    void SetNoticeAction(std::function<void()> action) { noticeAction = std::move(action); }
    // The tray chevron (replace mode: the Windows taskbar is shown for its icons).
    void SetTrayAction(std::function<void()> action) { trayAction = std::move(action); }
    // Put away while a fullscreen window is in front, or while the Windows taskbar is shown.
    void Conceal(bool fullscreen, bool tray);
    // Replace mode: the shell reports a fullscreen window coming or going.
    std::function<void(bool fullscreen)> fullscreenChanged;
    // Hover, RunningDots, Seconds and NotificationBadge of settings.json, read again.
    void ApplySettings();
    // The badge on the clock: 0 hides it.
    void SetNoticeCount(int count);
    // DockLayout.StartX and .Y in DIPs of the primary monitor: the start piece's left and the pills' top (the Now Bar
    // sits left of the start piece on that line).
    float StartX() const { return startDip; }
    float Top() const { return topDip; }
    bool StatusContains(POINT screen) const;
    // What a Fluid panel `holder` unfolds from; false when the dock is put away. The part is given up through the
    // returned functions: the start button and the search button go, the quick settings column and the clock go and the
    // status pill loses that width from its own side.
    bool PlanBud(DockPart part, const void* holder, Bud& bud);
    DockPart Taken() const { return taken; }
    // BatteryAnimation in the status pill (a charger was connected).
    void PlayCharge();
    // The status pill on screen, for the popups that grow out of it; false while the dock is put away.
    bool BarRect(RECT& box) const;

private:
    void Layout();
    void DrawStart();
    void DrawApps();
    void DrawStatus();
    void Take(DockPart part, float k, const void* holder);
    void ReleaseTaken(const void* holder);
    DockPart taken = DockPart::None;
    BatteryCharge charge;
    double charging = -1;  // seconds into the charging animation; -1 when none
    int connectedBefore = -1;
    bool chargeAnimation = true;
    float takenK = 0;
    const void* takenBy = nullptr;
    const void* planned = nullptr;  // the panel that planned last: only it moves the dock
    bool AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool StartMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitItem(int x) const;
    float ItemX(size_t index) const;
    int HitStatus(int x) const;
    void ClickStatus(int part);
    void ReadWifi();
    void SampleInk();
    void UseInk(const double* values);
    std::wstring PressKey(int index) const;
    const DockPress* PressOf(int index) const;
    void AnimateApps();
    void AnimateStart();
    void AnimateStatus();
    void Click(int index);
    // Reordering by dragging (dock/DockDrag.cpp).
    struct DockDrop {
        bool inside = false, after = false, pinned = true;
        std::wstring target;  // empty: the group itself
    };
    bool DragStart(int x, int y);
    void DragMove();
    void DragEnd(bool commit);
    DockDrop DropAt(POINT screen) const;
    // Keys and pinned state as they would stand after the drop.
    std::vector<std::pair<std::wstring, bool>> Arranged(const DockDrop& drop) const;
    void PreviewDrop(const DockDrop& drop);
    float SlideOf(const std::wstring& key) const;
    POINT dragOrigin{};
    std::wstring dragKey;
    DockDrop preview;
    std::map<std::wstring, Tween> slides;
    std::unique_ptr<Surface> ghost;
    // WindowPicker.Menu: the right-click menu of an app.
    void AppMenu(int index);
    void ScheduleClock();
    void Reserve(int heightPixels);

    bool replace;
    Surface start, apps, status;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<WifiWatcher> wifi;
    WifiWatcher::State network;
    std::vector<Pin> pins;
    std::vector<Item> items;
    WindowPreviews previews;
    // The previews follow the pointer over the apps (WindowPreviewManager.Enter / Leave).
    void PreviewHover();
    // The app name as the system tooltip (the C# ToolTip, enabled while the app has no windows), after 400 ms.
    HWND tip = nullptr;
    void ShowTip();
    void HideTip();
    HWND foreground = nullptr;
    int hover = -1, statusHover = -1;
    bool tracking = false, statusTracking = false, startHover = false, startTracking = false;
    // Traffic arrows as the C# dock: bit 1 = bytes sent since the previous read, bit 2 = received; -1 before two reads.
    int traffic = -1;
    long long lastSent = -1, lastReceived = -1;
    UINT shellHook = 0;
    int volume = 0;
    bool muted = false;
    float appsWidth = 0, startDip = 0, topDip = 0;
    bool appbar = false;
    // When each app was last started from the dock (GetTickCount64), to ignore a second press while it starts.
    std::map<std::wstring, unsigned long long> launching;
    std::string loggedOrder;
    std::function<void()> startAction;
    std::function<void()> searchAction;
    std::function<void()> quickAction, noticeAction, trayAction;
    bool concealedFull = false, concealedTray = false;
    int noticeCount = 0;
    bool hoverGrow = true, runningDots = true, seconds = true, noticeBadge = true;
    void ReadSettings();
    // RuntimeDockOrder: running apps that are not pinned keep the slot they got when they first appeared, in order of
    // their process start, so starting another app never moves them.
    std::vector<std::wstring> runtimeOrder;
    // Motion.Dock state per button (apps by key, "#search" for the search button), and the start piece's own.
    std::map<std::wstring, DockPress> presses;
    DockPress startPress;
    Tween startGrow;  // the whole start button grows to 1.09 under the pointer (220 ms, Smooth)
    int pressed = -1;
    ButtonPress statusPress[5];  // tray, quick settings, battery, show desktop, clock
    int statusDown = -1;
    bool startDown = false;
    // DockAdaptiveInk: per piece (start, apps, status) dark text over a light backdrop; known after the first reading.
    bool darkInk[3] = {false, false, false}, inkKnown[3] = {false, false, false};
    bool inkBusy = false;
};

}  // namespace otb
