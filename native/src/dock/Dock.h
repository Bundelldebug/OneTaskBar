#pragma once
#include <optional>
#include <atomic>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "dock/DockOverflow.h"
#include "dock/DexLayout.h"
#include "dock/PinnedTrayView.h"
#include "dock/WindowPreview.h"
#include "gfx/MovingPicture.h"
#include "gfx/Surface.h"
#include "launcher/FluidUnfold.h"
#include "shell/AppGroups.h"
#include "shell/AppWindows.h"
#include "dock/WindowDrop.h"
#include "shell/Pins.h"
#include "system/WifiWatcher.h"
#include "ui/BatteryPill.h"
#include "ui/Motion.h"
#include "ui/Spring.h"
#include "ui/DragTiming.h"
#include <shellapi.h>

namespace otb {

namespace data {
struct AppRef;
}

class AudioWatcher;
struct GlassMenuItem;
namespace rust {
class JumpList;
}

// The apps pill's slots (DIPs): the first item, the step, and the extra gap before apps that are not pinned.
constexpr float kAppPitch = 46, kAppGroupGap = 12;
// What is under the pointer on the apps window besides the apps (indexes).
constexpr int kSearchSlot = -2, kDesktopsSlot = -3, kDexStartSlot = -4, kDexAppsSlot = -5, kDexShowSlot = -6, kMoreSlot = -7, kDexBackSlot = -8;
constexpr UINT_PTR kTipTimer = 4, kAutoHideTimer = 5, kMoreTimer = 6;
// The parts of the dock a Fluid panel comes out of (C# DockHost.PlanFor): the start piece, the search button, the
// status pill's quick settings column and its clock.
// The entries of an app's right-click menu (DockInput.cpp has those for its windows).
enum AppMenuId { kOpenNew = 1, kPinStart, kPinDock, kTaskManager, kCloseWindows, kElevate = 7, kAddDivider, kBrowserWindow = 900, kBrowserPrivate };
enum class DockPart { None, Start, Search, Quick, Clock };
enum StatusPart { kTray, kQuick, kPower, kClock, kExtra, kInput = 8, kDesktopStrip = 9, kMediaLead = 10, kUpdate = 11 };
// The shell picture of a dock app.
std::wstring DockIconSource(const Pin& pin);
// What a status shortcut (DockStatusItems) is called.
std::wstring ShortcutName(const std::wstring& key);
// The identity the icon cache and the icon editor know the pin by: its catalog id when Start knows it.
std::wstring DockIconIdentity(const Pin& pin);
// A dock app is being launched, or its minimised window restored (`restore` does that): `icon` in screen pixels. True
// when the receiver shows an arrival of its own, and then calls `restore` itself.
inline std::function<bool(const Pin& pin, const RECT& icon, HWND minimized, std::function<void()> restore)> openingApp;

// The native dock, in the One UI 9.5 Windows style: a start piece, a pill of pinned and running apps and a status
// pill (volume, battery, clock), each a squircle of live blur along the bottom of the primary display.
// Preview mode floats it just above the C# dock's reserved band so both can run; replace mode reserves the bottom
// band itself as an appbar.
struct StartTile;
class Dock {
public:
    static bool PinTileAt(const StartTile& tile, POINT at);
    explicit Dock(bool replace, HMONITOR monitor = nullptr, bool showApps = true, bool showStatus = true,
                  std::function<int(bool&)> powerReader = {});
    // Win+number: app `index` of the row, or one more window of it.
    void OpenByNumber(int index, bool another);
    // Win+T and Win+B: the keyboard goes to the apps or the status area.
    void TakeKeyboard(bool onStatus);
    // --dock-input-test: the shortcuts on windows of its own.
    static bool CheckInput(std::string& report);
    void SetDisplayParts(bool showApps, bool showStatus);
    static bool CheckDex();
    static bool CheckRowMotion();
    static bool CheckPower();
    ~Dock();

    // For probes: the current items and the apps pill's window.
    struct Item {
        Pin pin;
        std::vector<HWND> windows;
        bool pinned = true;
        unsigned long long started = 0;  // earliest process start of its windows
        float width = 0;                 // of a button with a name (DockCombine); 0 for an icon alone
        bool further = false;            // one more window of the app before it, which carries its badge and progress
    };
    const std::vector<Item>& Items() const { return items; }
    HWND AppsWindow() const { return apps.Handle(); }
    // --panel-probe on a data copy: shows the row as while dragging app `from` onto app `to` (no input, nothing saved);
    // negative ends it.
    void ProbeDrag(int from, int to);
    // --panel-probe: keeps at most `capacity` places and opens the overflow panel; 0 restores the row.
    void ProbeOverflow(size_t capacity);
    void Refresh();
    // The dock pins were changed (a menu): read them again.
    void ReloadPins();
    // What the start piece does (the native Start menu); without it the piece opens the Windows Start menu.
    // What a corner of the screen can do, as saved in HotCornerTopLeft and its like.
    enum Corner { kCornerNone, kCornerDesktop, kCornerOverview, kCornerStart, kCornerSearch, kCornerNotices, kCornerQuick, kCornerLock, kCornerScreenOff, kCornerCount };
    void RunCorner(int action);
    void SetStartAction(std::function<void()> action) { startAction = std::move(action); }
    bool StartContains(POINT screen) const;
    // What the search button does (the native search); without it the button opens Windows search.
    void SetSearchAction(std::function<void()> action) { searchAction = std::move(action); }
    bool SearchContains(POINT screen) const;
    RECT SearchBounds() const;
    // What the status pill's quick settings and battery parts open (the native quick settings).
    void SetQuickAction(std::function<void()> action) { quickAction = std::move(action); }
    // The clock opens the notification centre (DockStatusItems "clock" -> ToggleNotifications).
    void SetNoticeAction(std::function<void()> action) { noticeAction = std::move(action); }
    // The status shortcuts other than show desktop (DockStatusItems), by key.
    std::function<void(const std::wstring& key)> shortcut;
    HWND StatusWindow() const { return Origin()->status.Handle(); }
    HMONITOR Monitor() const;
    bool LowerWidgetLane(RECT& lane) const;
    void ReserveLowerWidgets(float dips);
    std::function<void()> lowerLaneChanged;
    // The tray chevron (replace mode: the Windows taskbar is shown for its icons).
    void SetTrayAction(std::function<void()> action) { trayAction = std::move(action); }
    // The tray chevron in screen pixels.
    RECT TrayChevron() const;
    RECT PlaceCompanionStatus(const RECT& lane);
    void SetCompanionStatusScene(float opacity, bool interactive);
    void ReflowStatusFace(const void* owner,const RECT& visible);
    std::function<void()> companionStatusFootprintChanged;
    RECT CompanionStatusControl(bool notifications) const;
    bool CompanionStatusHit(POINT screen) const;
    RECT CompanionStatusSource() const;
    std::weak_ptr<int> StatusFaceLifetime() const {return statusFaceLife;}
    bool OwnsStatusFace(const void* owner) const {return statusFaceOwner==owner;}
    void ClaimStatusFace(const void* owner);
    void ReleaseStatusFace(const void* owner);
    void PaintStatusSource(ID2D1DeviceContext*,const D2D1_RECT_F&,float alpha);
    void SetPinnedTray(std::shared_ptr<PinnedTraySource> source, std::function<void(const RECT&)> more = {});
    // The desktops button; without one it sends Win+Tab.
    std::function<void()> desktopsAction;
    // The Dex bar's app list key.
    std::function<void()> appsAction;
    void ClosePreviews() { Origin()->previews.Close(); }
    // Put away while a fullscreen window is in front, or while the Windows taskbar is shown.
    void Conceal(bool fullscreen, bool tray);
    // Replace mode: the taskbar's auto-hide (DockAutoHide) puts the dock away until the edge is touched.
    void SetAutoHide(bool value);
    // Brings a put-away dock back (the edge, the Windows key).
    void Reveal();
    // Smoothly reveals the bottom dock over a fullscreen app when Start/Search opens, then slides back down on close.
    void RevealFullscreen();
    // A launcher panel, quick settings or the notification centre is open: the dock stays.
    std::function<bool()> panelsOpen;
    // The auto-hidden dock came or went (the Now Bar goes with it).
    std::function<void(bool shown)> shownChanged;
    // Replace mode: the shell reports a fullscreen window coming or going.
    std::function<void(bool fullscreen)> fullscreenChanged;
    // Cached app icons were marked stale after shell/update changes.
    std::function<void()> iconsChanged;
    // Hover, RunningDots, Seconds and NotificationBadge of settings.json, read again.
    void ApplySettings();
    // Whether the dock reserves its band (MaximizedBehindDock lets windows go behind it).
    // The badge on the clock: 0 hides it.
    void SetNoticeCount(int count);
    // DockLayout.StartX and .Y in DIPs of the primary monitor: the start piece's left and the pills' top (the Now Bar
    // sits left of the start piece on that line).
    float StartX() const { return startDip; }  // monitor DIPs, the dock size included
    // Custom MediaBesideTray: the media capsule sits inside the status capsule, left of the tray (`width` in dock DIPs,
    // 0 for none); StatusLeft is the status capsule's left edge in monitor DIPs, statusMoved fires when it moves.
    void SetMediaInside(float width);
    float StatusLeft() const { return statusDip; }
    float StatusWide() const { return statusWidth; }
    // with the apps at the left, the media capsule sits in the free span between the
    // apps and the status capsule (monitor DIPs).
    bool AppsLeft() const { return appsLeft; }
    float AppsRight() const { return appsRightDip; }
    // the start button on screen while the apps sit at the left (Start opens above it then).
    bool StartLeftRect(RECT& box) const;
    // with the apps at the left, the search button (or the start button without it) for the search panel.
    bool SearchLeftRect(RECT& box) const;
    std::function<void()> statusMoved;
    std::function<void()> mediaLeadPressed;  // a press on the media capsule's room inside the status capsule
    float Top() const { return topDip; }
    bool StatusContains(POINT screen) const;
    // What a Fluid panel `holder` unfolds from; false when the dock is put away. The part is given up through the
    // returned functions: the start button and the search button go, the quick settings column and the clock go and the
    // status pill loses that width from its own side.
    bool PlanBud(DockPart part, const void* holder, Bud& bud);
    DockPart Taken() const { return Origin()->taken; }
    // BatteryAnimation in the status pill (a charger was connected).
    void PlayCharge();
    // The status pill on screen, for the popups that grow out of it; false while the dock is put away.
    bool BarRect(RECT& box) const;
    std::string CheckGeometry() const;
    void SetMediaSpace(float length);
    // The start piece moved (apps came or went): what sits beside it looks again.
    std::function<void()> laidOut;

private:
    friend class DockDisplays;
    friend struct FeatureChecks;
    friend class PinnedTrayChecks;
    Dock* Origin() const;
    void Select();
    static inline std::vector<Dock*> tileDocks;
    static inline Dock* selected = nullptr;
    Dock* master = nullptr;
    HMONITOR fixedMonitor = nullptr;
    std::function<void()> pinsMirror;
    std::function<void(int)> noticeMirror;
    std::function<void(bool)> trayMirror, autoHideMirror;
    void Layout();
    void MoveRow(const RECT& row, const RECT& button, bool vertical);
    void PlaceRow();
    void SettleRow();
    struct RowMotion {
        Spring along, length;
        RECT apps{}, start{};
        HMONITOR monitor = nullptr;
        float scale = 0;
        bool vertical = false, known = false;
    } rowMotion;
    char rowKey = 0;
    float rowExtent = 0;
    static constexpr UINT kAppbarMessage = WM_APP + 42;
    static constexpr UINT kDisplayReflowMessage = WM_APP + 195;
    static constexpr UINT kUpdateMessage = WM_APP + 196;
    static constexpr UINT kCoveredMessage = WM_APP + 197;  // core/RustFeatures.h otb_cover_watch
    void QueueDisplayReflow();
    bool NeedsReservation(int pixels, const RECT& bounds) const;
    void LayoutSide(const MONITORINFO& info);
    void DrawSideStatus();
    int SideStatusHit(float dip) const;
    int Along(LPARAM point) const;
    D2D1_POINT_2F AppPoint(float along, float across) const;
    D2D1_RECT_F AppRect(const D2D1_RECT_F& logical) const;
    RECT AppColumn(float along, float length) const;
    int sideLeft = 0, sideStatusTop = 0;
    float mediaSpace = 0;
    float lowerWidgetDips = 0;
    RECT lowerTarget{}, lowerStartRow{};
    bool lowerMoving = false;
    float MinimumApps(float statusAt) const;
    // DockDex.cpp: the Dex bar.
    void LayoutDex(const MONITORINFO& info);
    void DrawDexBar(ID2D1DeviceContext* context);
    int HitDex(float dip) const;
    D2D1_RECT_F DexSlot(int slot) const;
    void LayoutCompanionTopStatus(const MONITORINFO&);
    bool companionStatusScene = false;
    RECT companionStatusLane{}, companionStatusPanel{};
    std::shared_ptr<int> statusFaceLife=std::make_shared<int>(0);
    const void* statusFaceOwner=nullptr;
    void PaintStatusInk(ID2D1DeviceContext*);
    void ShowSides();  // the start and status pieces, which the Dex bar does without
    dex::Row dexRow{};
    float dexLeft = 0, pitch = kAppPitch, groupGap = kAppGroupGap;
    static LRESULT CALLBACK EdgeProcedure(HWND window, UINT message, WPARAM w, LPARAM l);
    bool Busy();   // a press, a drag, a menu, the previews or an open panel
    bool InUse();
    void CheckAutoHide();
    void Present(bool show);
    void ApplyPresence();
    bool hideBorderless = false;
    bool autoHide = false, away = false, menuOpen = false, fullRevealed = false;
    HWND edge = nullptr;
    ULONG shellIconWatch = 0;
    ULONGLONG usedAt = 0, fullRevealAt = 0, iconStalePollAt = 0;
    POINT restPoint{};
    ULONGLONG pointerMovedAt = 0;
    float presence = 1;
    Tween presenceTween;
    char slideAway = 0;  // the frame clock key of the auto-hide motion
    int pillTop = 0, startTop = 0;
    void DrawStart();
    void DrawApps();
    void DrawStatus();
    void DrawDuo(ID2D1DeviceContext* context, float centre);
    void Take(DockPart part, float k, const void* holder);
    void ReleaseTaken(const void* holder);
    DockPart taken = DockPart::None;
    BatteryCharge charge;
    std::function<int(bool&)> powerReader;
    int ReadBattery(bool& connected) const { return powerReader ? powerReader(connected) : BatteryLevel(connected); }
    double charging = -1;  // seconds into the charging animation; -1 when none
    bool duoStatus = false;  // DuoStatusIcon: one ring gauge for the battery, Wi-Fi and volume
    float duoPhase = -1;     // its plug-in pulse; negative when none
    double duoElapsed = 0;
    int connectedBefore = -1;
    bool chargeAnimation = true;
    float takenK = 0;
    const void* takenBy = nullptr;
    const void* planned = nullptr;  // the panel that planned last: only it moves the dock
    bool AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void FullscreenAppChanged(bool entered, HWND front);
    void LookForCover(HWND front);
    int coverLooks = 0;  // looks left after a fullscreen report nothing on the screen explained
    bool HandleAppDelays(WPARAM wParam);
    bool StartMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitItem(int x) const;
    float ItemX(size_t index) const;
    float ItemWidth(size_t index) const { return index < items.size() && items[index].width > 0 ? items[index].width : pitch; }
    // DockLabels.cpp: the windows of the apps side by side with their names.
    int combine = 0;
    std::vector<HWND> windowOrder;
    size_t SeenAt(HWND window) const;
    void SplitWindows(float room);
    float RowWidth(size_t count) const;
    std::wstring LabelOf(const Item& item) const;
    void DrawLabel(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const Item& item, float x, float fade, bool hot) const;
    // DockKeys.cpp: every part that can be pressed, for the keyboard and for screen readers.
    struct Stop {
        int id;
        HWND window;
        D2D1_RECT_F at;  // along the dock, as AppRect takes it
        std::wstring name;
    };
    int stopAt = 0;  // where the keyboard is; 0 nowhere
    HWND keyboardFrom = nullptr;
    std::vector<Stop> Stops() const;
    std::wstring SlotName(int slot) const;
    std::wstring PartName(int part) const;
    void OfferAccess();
    void PressStop(int id);
    void StepStop(int by);
    void LeaveKeyboard(bool giveBack);
    void DrawStops();
    void DrawStop(ID2D1DeviceContext* context, HWND window) const;
    bool StopKey(UINT message, WPARAM key);
    static void CheckStops(auto& check, auto& pump, auto& dock);
    // DockPlaces.cpp: folders and files kept among the apps, and the places between the apps where more can be dropped.
    std::unique_ptr<class FolderPanel> folder;
    int dropGap = -1;
    int GapAt(int along) const;
    void PinPaths(const std::vector<std::wstring>& paths, int gap);
    void PickFolder();
    // DockGroups.cpp
    std::unique_ptr<class GroupPanel> group;
    std::vector<groups::App> OpenApps() const;
    RECT ButtonOf(const std::wstring& key) const;
    void NewGroup();
    bool MergeApps(const std::wstring& source, const std::wstring& target);
    bool KeepGroup(const std::wstring& id);
    void AddToAppFolder(const std::wstring& id, const Pin& pin);
    void DrawFolderIcon(ID2D1DeviceContext* context, const Item& item, const D2D1_RECT_F& box, float fade) const;
    void DropGroup(const std::wstring& id);
    void ShowGroup(const std::wstring& id, bool naming);
    std::vector<HWND> GroupWindows(const std::wstring& program) const;
    void CloseGroup(const std::wstring& id);
    void GroupMenu(const Item& item);
    void DrawGroupIcon(ID2D1DeviceContext* context, const Item& item, const D2D1_RECT_F& box, float fade) const;
    static void CheckFolderDrop(auto& check, auto& pump, auto& dock);
    static void CheckGroups(auto& check, auto& pump, auto& dock);
    void OpenPlace(const Item& item);
    void PlaceMenu(const Item& item);
    void DrawGap(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const;
    static void CheckPlaces(auto& check, auto& pump, auto& dock);
    static void CheckCover(auto& check, auto& pump, auto& dock);
    static void CheckDividers(auto& check, auto& pump, auto& dock);
    // dock/DockPlaces.cpp: a thin line behind the pin `key`.
    void AddDivider(const std::wstring& key);
    void DividerMenu(const Item& item);
    void NarrowDividers();
    // A window taken by its preview (dock/DockDrag.cpp).
    void PullWindow(HWND window, POINT at, WindowPreviews::Pull what);
    void PutWindow(HWND target, HWND partner, const WindowDropPlan& plan);
    WindowDropPlan pullPlan;
    // Apps whose last window was closed, the last one first; what runs again is left out when they are offered.
    std::vector<Item> closedApps;
    std::wstring folderTitles;
    void NoteClosed(const std::vector<Item>& next);
    std::vector<Item> Closed() const;
    static void CheckLabels(auto& check, auto& pump, auto& dock);
    int HitStatus(int x) const;
    void ClickStatus(int part);
    void WatchCover(bool fullscreen);
    void RunShortcut(const std::wstring& key);
    void ReadWifi();
    void SampleInk();
    void UseInk(const double* values);
    std::wstring PressKey(int index) const;
    const DockPress* PressOf(int index) const;
    void AnimateApps();
    void AnimateStart();
    void AnimateStatus();
    void Click(int index);
    void ClickItem(Item item);
    RECT IconOnScreen(const Item& item) const;
    // The apps that do not fit (DockOverflow): `all` is the whole row, `items` what the dock shows of it.
    std::vector<Item> all, hidden;
    std::unique_ptr<DockOverflowPanel> overflow;
    size_t forcedCapacity = 0;
    float moreX = 0;
    void SplitOverflow(float statusX);
    std::vector<DockOverflowPanel::Entry> OverflowEntries() const;
    void ToggleOverflow();
    RECT MoreKey() const;
    // Reordering by dragging (dock/DockDrag.cpp).
    struct DockDrop {
        bool inside = false, after = false, pinned = true;
        std::wstring target;  // empty: the group itself
        bool folder = false;
    };
    bool DragStart(int x, int y);
    void DragMove();
    void DragEnd(bool commit);
    // DockWindowDrop: outside the dock the app's window would open where the preview shows.
    void PlaceApp(const std::wstring& key, const WindowDropPlan& plan, HWND partner);
    void PlaceWindow(const std::wstring& key);
    bool windowDrop = true;
    std::unique_ptr<WindowDropPreview> dropPreview;
    WindowDropPlan dropPlan;
    HWND dropPartner = nullptr;
    // A drop on an app with no window yet: it is started and placed when its window comes (6.5 s).
    struct PendingDrop {
        std::wstring key;
        WindowDropPlan plan;
        HWND partner = nullptr;
        int tries = 0;
    } pendingDrop;
    DockDrop DropAt(POINT screen) const;
    // Keys and pinned state as they would stand after the drop.
    std::vector<std::pair<std::wstring, bool>> Arranged(const DockDrop& drop) const;
    void PreviewDrop(const DockDrop& drop);
    float SlideOf(const std::wstring& key) const;
    POINT dragOrigin{};
    std::wstring dragKey;
    DockDrop preview, pendingDockDrop;
    bool pendingDockActive = false;
    double dockDragHold = 0;
    DragTiming dragTiming = DragTiming::For(prefs::kDragSpeed.fallback);
    std::map<std::wstring, Tween> slides;
    std::unique_ptr<Surface> ghost;
    // WindowPicker.Menu: the right-click menu of an app, and the taskbar menu on non-app dock areas.
    void AppMenu(Item item);
    void ShowDockMenu();
    void NameRunningApp(const Item& item, data::AppRef& ref);
    void ScheduleClock();
    void Reserve(int heightPixels);

    bool replace;
    bool displayApps = true, displayStatus = true;
    Surface start, apps, status;
    PinnedTrayView pinnedTray;
    float updateX = 39, updateWidth = 0;
    float quickX = 39;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<WifiWatcher> wifi;
    WifiWatcher::State network;
    std::vector<Pin> pins;
    std::vector<Item> items;
    WindowPreviews previews;
    // The previews follow the pointer over the apps (WindowPreviewManager.Enter / Leave).
    void PreviewHover();
    // The app name as the system tooltip (the C# ToolTip, enabled while the app has no windows), after 400 ms.
    void ShowTip();
    void HideTip();
    // DockInput.cpp: the middle button, the wheel, files dropped on an app, the window entries of its menu.
    void AcceptFiles();
    void DropOver(int index, int gap = -1);
    bool DropTimer(WPARAM id);
    void DropFiles(const std::vector<std::wstring>& paths);
    void CycleWindows(const Item& item, int step);
    void LastWindow(const Item& item);
    void OpenAnother(const Item& item);
    bool ModifiedClick(const Item& item);
    void TileWindows(const Item& item);
    bool MiddleButton(UINT message, LPARAM point);
    bool WheelOverApps(WPARAM w, LPARAM point);
    bool WheelOverStatus(WPARAM w);
    bool MiddleOverStatus(UINT message);
    static bool AddJumpList(const rust::JumpList& jump, std::vector<GlassMenuItem>& entries);  // true when the app names tasks
    // `endTask`: "End task" stands above closing, as on the Windows taskbar, instead of among the window's actions.
    void AddWindowActions(const Item& item, const std::wstring& program, bool endTask, std::vector<GlassMenuItem>& entries);
    static void AddCloseAction(const Item& item, const std::wstring& program, bool endTask, std::vector<GlassMenuItem>& entries);
    bool RunWindowAction(int choice, const Item& item, const std::wstring& program, const rust::JumpList* jump);
    int dropOver = -1, middle = -1, middleClick = 0, appWheel = 0, statusWheel = 0;
    bool statusMiddle = false, wheelWindows = true, wheelVolume = true;
    HWND cycled = nullptr;
    ULONGLONG cycledAt = 0;
    // The readings among the status shortcuts ("cpu", "memory", "network"), and the tooltips and menu of the capsule.
    static constexpr UINT_PTR kMeterTimer = 9;
    static bool IsMeter(const std::wstring& key);
    static bool IsOwnProcessItem(const Item& item);
    float ExtrasWidth(size_t count) const;
    void DrawMeter(ID2D1DeviceContext* context, const std::wstring& key, D2D1_POINT_2F at, D2D1_COLOR_F ink, bool tight) const;
    void WatchMeters(bool battery);
    bool StatusInputTimer(WPARAM id);
    std::wstring StatusWords(int part) const;
    void StatusTip(int part);
    void AddStatusActions(int part, std::vector<GlassMenuItem>& entries) const;
    bool RunStatusAction(int choice);
    int meterSeen = -1;
    HWND foreground = nullptr;
    int hover = -1, statusHover = -1;
    bool tracking = false, statusTracking = false, startHover = false, startTracking = false;
    // Traffic arrows as the C# dock: bit 1 = bytes sent since the previous read, bit 2 = received; -1 before two reads.
    int traffic = -1;
    long long lastSent = -1, lastReceived = -1;
    UINT shellHook = 0;
    // windows asking for attention (HSHELL_FLASH), until they are brought forward; a program per window.
    std::set<HWND> flashing;
    // The glow of a window that asks rises and falls for a while and then stays: it may be hours until somebody looks.
    // Their glow goes up and down until then; only their own cells are drawn for it.
    void NoteFlash(HWND window);
    void PulseAttention();
    int partItem = -1;  // the cell being drawn alone
    std::function<void()> attentionDrawn;  // checks: told of every step drawn
    bool DrawLoadingParts();
    struct AppSignal {
        int titleCount;
        bool alert;
        double progress;
        bool muted;
        std::wstring label;
        bool operator==(const AppSignal&) const = default;
    };
    AppSignal ReadAppSignal(const Item& item) const;
    bool AppSignalsChanged() const;
    std::vector<AppSignal> paintedAppSignals;
    std::map<std::wstring, int> badgeSeen;  // the title count last seen with its window in front
    std::set<std::wstring> alertSeen;       // taskbar badges seen with the window in front
    bool badgeLoaded = false;
    mutable std::map<HWND, std::wstring> programs;
    std::shared_ptr<const std::vector<AppWindow>> shownWindows;  // the list the row was made from
    std::wstring ProgramOf(const Item& item) const;
    int volume = 0;
    bool muted = false;
    float appsWidth = 0, startDip = 0, topDip = 0;
    bool appbar = false;
    bool reservingBand = false, bandDirty = false, displayReflowPosted = false;
    RECT reservedBounds{};
    std::function<UINT_PTR(DWORD, APPBARDATA*)> appbarProbe;
    int reservedBand = 0;  // pixels the appbar holds
    UINT reservedSide = 3;  // ABE_BOTTOM or ABE_TOP
    HMONITOR reservedMonitor = nullptr;
    // When each app was last started from the dock (GetTickCount64), to ignore a second press while it starts.
    struct LaunchMark {
        ULONGLONG since = 0;
        std::shared_ptr<std::atomic_bool> failed;
        bool Active(ULONGLONG now) const { return now - since < 6000 && !failed->load(); }
    };
    std::map<std::wstring, LaunchMark> launching;
    bool loadingTimer = false;
    // The running part of the bar under a busy app: a picture that is only moved, one for each such app.
    struct Runner {
        MovingPicture picture;
        D2D1_RECT_F at{};
    };
    std::map<std::wstring, std::unique_ptr<Runner>> runners;
    bool Runs(size_t index) const;
    D2D1_RECT_F RunnerAt(size_t index) const;
    bool PlaceRunner(size_t index);
    void SyncRunners();
    std::string loggedOrder;
    std::function<void()> startAction;
    std::function<void()> searchAction;
    std::function<void()> quickAction, noticeAction, trayAction;
    bool concealedFull = false, concealedTray = false;
    HWND fullscreenOwner = nullptr;
    void RecheckFullscreen(HWND foreground);
    void KeepShown();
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
    ButtonPress statusPress[12];  // tray, quick settings, battery, clock, up to four shortcuts, 한/A, show-desktop, media lead, Windows Update
    // The buttons before the apps (DockSearchButton, DockDesktopsButton) and where the apps start.
    bool hideCovered = false, covered = false;  // auto-hide only while a window lies over the dock
    void WatchCover();
    void CoverChanged(bool now);
    bool searchButton = true, desktopsButton = true, behindDock = false;
    bool systemStart = false;  // NativeStartButton: the start piece shows Windows' mark and opens Windows Start
    bool localWindowsOnly = false;
    float appFirst = 94, desktopsX = 52;
    // DockStatusItems, DockClockMode and the status capsule's columns.
    std::vector<std::wstring> extras;
    int clockMode = 0;
    // DockSpacing (above/below the bar), DockEdgeGap (screen sides), DockStartGap (start piece to apps),
    // DockAppsLeft, ShowDesktopButton (thin strip right of the clock) and the 한/A input indicator before the battery.
    float spacing = 12, edgeGap = 12, startGap = 12, inputWidth = 0, inputX = 0, stripWidth = 0;
    bool previewsAtPress = false;
    float lead = 0, mediaInside = 0, statusDip = -1, appsRightDip = -1;  // room for the media capsule before the tray
    bool appsLeft = false, desktopStrip = false, startLogo = false;
    bool showInputLanguage = false, coloredCharging = false;
    // live watts in the battery pill and the unplug bolt fade (ChargeTransitionMs).
    int lastConnected = -1;
    double unplugAt = 0;  // FrameClock::Milliseconds
    static constexpr UINT_PTR kPlaceTimer = 0x6175;  // waiting for a dropped app's window (DockDrag.cpp)
    PillOptions PowerOptions(int battery, bool connected);
    std::wstring inputLabel = L"A";
    float statusWidth = 306, clockWidth = 94, clockX = 205, extrasX = 181, powerX = 123, powerWidth = 58;
    int statusDown = -1;
    bool startDown = false;
    // DockAdaptiveInk: per piece (start, apps, status) dark text over a light backdrop; known after the first reading.
    bool darkInk[3] = {false, false, false}, inkKnown[3] = {false, false, false};
    bool inkBusy = false;

    static void CheckOverflowGeometry(auto& record, auto& dock);
    static void PopulateDexPins(auto& dock);
    static bool CheckWorkAreaRestored(auto& original, bool& passed, auto& checks, auto& record, HWND& active,
        RECT& workBefore);
    static void CheckPlannedRow(auto& record, auto& closeTo);
    static void CheckDexHits(auto& record, auto& closeTo, auto& dock);
    static void CheckDexPosition(auto& record, auto& dock, RECT& bounds, float& scale);
    static void CheckLowerBounds(auto& record, auto& closeTo, auto& dock, RECT& bounds, float& scale, bool& saved,
        MONITORINFO& where);
    void PaintWirelessStatus(ID2D1DeviceContext*& context, const bool& quickTaken, auto& part);
    void PaintQuickStatus(ID2D1DeviceContext* context, float left, float centre);
    void PaintStatusTime(ID2D1DeviceContext*& context, const bool& clockTaken, auto& brush, auto& part);
    void PaintStatusPress(ID2D1DeviceContext*& context, int& index, float& centreX, auto& body);
    void PaintStatusDot(ID2D1DeviceContext*& context, const bool& clockTaken);
    void AddApplicationActions(auto& item, auto& ref, bool& onStart, auto& entries, auto& places, std::wstring& program, const rust::JumpList* jump);
    void AddPinnedActions(auto& entries, auto& places);
    void ActivateDockProcess(int& index);
    void ActivateItemWindow(auto& item);
    bool TrackOverflowHover(WPARAM& wParam, LPARAM& lParam);
    bool ReleaseAppPress(LPARAM& lParam, LRESULT& result);
    bool UpdateWindowAttention(WPARAM& wParam, LPARAM& lParam);
    bool RefreshFlashingApps();
    bool RefreshVisibleApps();
    bool UpdatePreviewItems(LPARAM& lParam, LRESULT& result);
    bool OpenStartMenu();
    bool TrackStartBounds(LPARAM& lParam);
    void SendStartKeys();
    bool ShowStatusMenu();
    void UpdateBatteryState();
    bool TrackStatusHover(LPARAM& lParam);
    bool ReleaseStatusPress(LPARAM& lParam);
    bool RefreshPinnedStatus();
    bool UpdateInputLabel();
    bool UpdateWifiStatus();
    void LoadDockOptions(auto& settings);
    void MatchPinnedApps(auto& next, auto& window);
    Item* OwnerById(auto& next, auto& window);
    Item* OwnerByProgram(auto& next, auto& window, bool winWeb);
    Item* OwnerRunning(auto& next, auto& window, bool winWeb);
    void ApplyRuntimeOrder(auto& next);
    void MeasureStatusClock(float& screenWidth);
    void PlaceStartPiece(MONITORINFO& info, float& scale, float& statusX, float& x, int& height, const bool& atTop,
        int& top, auto& px);
    void MeasureStatusLimit(float& statusLimit);
    void PositionDockBand(HMONITOR& monitor, MONITORINFO& info, float& scale, int& height, const bool& atTop, int& inset);
    bool PlaceSearchPiece(MONITORINFO& info);
    void ScaleDockPieces(MONITORINFO& info, float& scale, float& statusX, float& x, int& top);
    void ReserveMediaSpace(float& screenWidth, float& statusLimit);
    bool ResolveDockMonitor(MONITORINFO& info);
    void DrawPinnedItem(float& scale, ID2D1DeviceContext*& context, auto& brush, auto& item, float& fade,
        D2D1_RECT_F& box);
    void DrawLauncherButtons(ID2D1DeviceContext*& context, const bool& dex, auto& brush);
    void DrawMuteMark(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& box, float cell, float fade) const;
    void DrawAppIndicator(const ULONGLONG& now, bool& animateLoading, ID2D1DeviceContext*& context, const bool& dex,
        auto& brush, size_t& index, auto& item, float& centre, float& cell, float& fade);
    void DrawAppBadge(ID2D1DeviceContext*& context, auto& brush, size_t& index, float& fade, D2D1_RECT_F& box,
        int& count, bool& front, const std::wstring& key);
    void DrawAppMotion(const ULONGLONG& now, bool& animateLoading, float& scale, ID2D1DeviceContext*& context,
        const bool& dex, auto& brush, const float& iconSize);
    void DrawDexOverflow(const ULONGLONG& now, bool& animateLoading, float& scale, ID2D1DeviceContext*& context);
    void ReserveAppBarEdge(int& heightPixels, auto& data, auto& send, MONITORINFO& info);
    void AnimatePresence();
    void ConfigureAutoHideEdge();
    void ReserveDexBand(const MONITORINFO& info, int& height);
    void PlaceDexMonitor(const MONITORINFO& info, float& scale, int& height);
    void DrawDexSearch(ID2D1DeviceContext*& context, auto& brush);
    void CommitPinDrop(bool commit, const std::wstring& key, const DockDrop& drop, const std::vector<std::pair<std::wstring, bool>>& order);
    static void CheckPowerClock(auto& fixture, auto& record, auto& dock, auto& broadcast, auto& capture,
        auto& colourful);
    static bool SamplePowerPixel(auto& dock);
    static void CheckDisconnectState(auto& record, bool& plugged, auto& dock, auto& broadcast);
    static bool CheckPowerChanges(auto& original, auto& fixture, bool& passed, auto& checks, auto& record);
    static void CheckPendingLaunch(auto& check, auto& dock);
    static void CheckLoadingParts(auto& check, auto& pump, auto& dock);
    static void CheckAttention(auto& check, auto& pump, auto& dock);
    static void CheckPreviewShapes(auto& check, auto& pump, auto& previews, const RECT& button);
    static void PrepareMotionTiles(auto& check, auto& pump, auto& rect, HWND& one, HWND& two, HWND& three, auto& previews,
        MONITORINFO& info, LONG& cx);
    static void CreateRowWindows(auto& check, auto& pump, auto& rect, auto& dock, RECT& newPlane,
        RECT& planeButton);
    static void PumpRowMotion(const ULONGLONG& end);
    static bool FinishRowReport(bool& passed, auto& checks);
    static void CheckAppPositions(auto& dock);
    static void RestoreRowSettings(auto& original);
    static void CheckLeftAlignedResize(auto& check, auto& pump, auto& rect, auto& dock, RECT& longer, RECT& newPlane,
        RECT& planeButton);
    static void CheckInterruptedResize(auto& check, auto& pump, auto& rect, auto& dock, const RECT& during,
        RECT& shorter, RECT& shorterButton);
    static void CheckButtonMovement(auto& check, auto& rect, auto& dock, const RECT& base, RECT& longer,
        RECT& movedButton);
    static void CheckWidthGrowth(auto& check, auto& rect, auto& dock, const RECT& base, const RECT& button,
        RECT& longer, const RECT& during);
    void DrawSideClock(ID2D1DeviceContext*& context, auto& ink, auto& part);
    void DrawSideWifi(ID2D1DeviceContext*& context, auto& ink, auto& part, float& quickOffset);
    void DrawSideBluetooth(ID2D1DeviceContext*& context, auto& ink, bool& quickTaken, bool& clockTaken, auto& part);
    void PlaceSideDock(const MONITORINFO& info, float& scale, float& length);
    static void CheckDesktopCapture(auto& fixture, auto& record, auto& closeTo, auto& dock, RECT& bounds, float& scale,
        auto& top);
    static bool ExerciseDexScale(auto& original, auto& fixture);
    std::optional<bool> HandleAppShortcuts(UINT& message, LPARAM& lParam);
    std::optional<bool> HandleAppTimers(UINT& message, WPARAM& wParam);
    std::optional<bool> HandleAppHover(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleAppButtons(UINT& message, LPARAM& lParam, LRESULT& result);
    std::optional<bool> HandleStartPointer(UINT& message);
    std::optional<bool> HandleStatusTimers(UINT& message, WPARAM& wParam);
    std::optional<bool> HandleStatusPointer(UINT& message, LPARAM& lParam);
    static void CheckSettledRow(auto& check, auto& pump, auto& rect);
};

}  // namespace otb
