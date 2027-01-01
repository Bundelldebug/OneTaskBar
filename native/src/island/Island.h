#pragma once
#include "ui/MediaCard.h"
#include <optional>
#include <functional>
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "activity/Activities.h"
#include "gfx/Surface.h"
#include "system/MediaSession.h"
#include "system/NotificationFeed.h"
#include "ui/Marquee.h"
#include "ui/Spring.h"

namespace otb {

class AudioWatcher;
class ActivityOrigin;
class DetailPanel;
struct Bud;

// The native Dynamic Island at the top centre of the primary display, black in every version, as the MacBook island
// of the owner's reference videos (IslandMac.cpp).
// - At rest a small pill. With a live activity (screen recording, timer, stopwatch, media) a compact pill; the others
//   stand beside it as circles (two at most). A press on a circle brings it into the pill, a press on the pill opens
//   its card, a press outside closes the card.
// - Volume changes and plugging in the charger show a wider capsule with a segmented level for a moment.
// The shape springs first; the content comes in after it, out of a blur.
class Island {
public:
    Island();
    static bool CheckOrder();
    static bool CheckReference();
    ~Island();

    void ShowVolume(int volume, bool muted);
    // The keyboard's brightness in place of the bar at the bottom; false while the island cannot take it.
    bool ShowBrightness(int percent);
    void ShowCharge(int percent);
    // A new Windows notification in place of its popup (IslandNotificationView) for 7 s; the pointer holds it, a press
    // runs `open`, the chevron folds it. False while the island cannot take it (hidden or its card open).
    bool ShowNotice(const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open);
    void SetExpanded(bool expanded);
    // --island-test: a sample track in place of the playing one.
    // fixed: isolated flight fixture; incoming device/session events cannot replace its synthetic target.
    void ProbeMedia(const MediaSession::State& sample, bool fixed = false);
    // Draws again after the version, colour mode or island style changed.
    void Refresh();
    void RefreshSafeArea();
    float SafeAreaHeight() const;
    bool SafeAreaBlack() const { return safeBlack; }
    static inline std::function<void(bool)> safeAreaChanged;
    // Set while the app is the taskbar: the island then holds the top band so maximized windows stand below it
    // (not while the top bar, which holds the same band, is on).
    static inline bool holdsBand = false;
    // The squircle card's output key: the sound page.
    static inline std::function<void()> openSound;
    // The pill's dashboard (Oriel's "rest on it, and it opens"): the notification centre and the calendar, and the
    // notifications it sums up.
    static inline std::function<void()> openNotices, openCalendar;
    static inline std::function<std::vector<NotificationFeed::Item>()> recentNotices;
    static inline std::function<void(const Bud&)> openOutput;
    // --island-test: the pill's day, opened or folded without a pointer.
    void ProbeDashboard(bool show) {
        dashHeld = show;
        ShowDashboard(show);
    }
    // --island-test: presses the next activity's sliver or circle.
    void ProbeSwitch(int side) { Step_(side); }
    D2D1_RECT_F Shape() const { return current; }
    HWND Handle() const { return surface.Handle(); }
    float Scale() const { return surface.Scale(); }
    bool Expanded() const { return content.kind == Kind::Card || content.kind == Kind::Dashboard; }
    // The media pill in screen pixels, for a window flying into it; false while the island shows something else.
    bool FlightTarget(HMONITOR on, RECT& rect) const;
    bool ClockFlightTarget(HMONITOR on, RECT& rect) const;
    bool ActivityFlightTarget(HMONITOR on, RECT& rect, const std::wstring& key) const;
    const MediaSession::State& Media() const { return media; }

private:
    friend struct ReferenceShellChecks;
    friend bool RunFlightTest();
    friend struct FlightChecks;
    void UpdateSafeArea(HWND foreground);
    void WatchSafeArea(bool on);
    static void CALLBACK SafeAreaEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    std::vector<HWINEVENTHOOK> safeHooks;
    std::unique_ptr<Surface> safeCurtain;
    HWND safeTarget = nullptr;
    RECT safeBounds{};
    bool safeBlack = false, safeQueued = false;
    static constexpr UINT kSafeAreaMessage = WM_APP + 155;
    friend class DetailPanel;
    Bud OutputOrigin();
    std::unique_ptr<ActivityOrigin> outputOrigin;
    enum class Kind { Idle, Compact, Volume, Charge, Card, Notice, Dashboard };
    // What a compact pill or card is about, in the order they take the pill.
    struct Source {
        enum Value { None, Recording, Timer, Stopwatch, Media, External };
        Value kind = None;
        std::shared_ptr<const std::wstring> identity;
        Source(Value kind = None, std::wstring key = {}) : kind(kind) {
            if (!key.empty()) identity = std::make_shared<const std::wstring>(std::move(key));
        }
        const std::wstring& Key() const { static const std::wstring empty; return identity ? *identity : empty; }
        bool operator==(const Source& other) const { return kind == other.kind && Key() == other.Key(); }
        bool operator==(Value value) const { return kind == value; }
        bool operator>(const Source& other) const { return kind == other.kind ? Key() > other.Key() : kind > other.kind; }
        explicit operator int() const { return int(kind); }
    };
    struct Content {
        Kind kind = Kind::Idle;
        int value = 0;
        bool muted = false;
        Source source = Source::None;
        bool light = false;  // a Volume moment that is about the brightness
    };
    // The pressable places of the last picture.
    enum Hot : int { kBack = 1, kPlay, kForward, kSeek, kOpen, kClose, kStop, kHead, kShuffle, kRepeat, kOutput, kCover, kClockToggle, kClockReset, kClockLap, kSourcePick, kSourceList,
                     kDashTimer = 60, kDashStash, kDashTodo, kDashNotices, kDashWeek, kDashActivity, kLiveAction = 1000 };
    struct Spot {
        D2D1_RECT_F rect;
        int id;
        Source source;
    };

    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    bool GestureMessage(UINT message, WPARAM w, LPARAM l);
    void PlaceHost();
    void WatchOrder(bool watch);
    void WatchOutside(bool watch);
    void KeepAbove();
    void QueueOrder(bool showing = false);
    static void CALLBACK ForegroundEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static constexpr UINT kOrderMessage = WM_APP + 265;
    HWINEVENTHOOK orderHook = nullptr;
    bool orderPosted = false;
    std::function<void(const std::wstring&)> probeOpenMedia;
    void Band(bool on);
    bool banded = false;
    // The live sources now, the pill's first.
    std::vector<Source> Sources() const;
    void ReadDeck(Source selected);
    std::vector<Source> deckSources;
    size_t fromHeaders = 0;
    struct DeckText {
        Source source;
        double bucket = -1;
        float width = 0;
        std::shared_ptr<const NotificationFeed::Item> notice;
        std::wstring device;
        std::wstring locale;
        Com<IDWriteTextLayout> layout;
        Com<ID2D1SolidColorBrush> brush;
    };
    std::array<DeckText, 2> deckText;
    std::wstring deckDevice;
    Com<IUnknown> deckBrushOwner;
    void DrawDeckCaption(ID2D1DeviceContext* context, size_t depth, Source source, const activity::Item* item,
                         const D2D1_RECT_F& box, float width, float alpha);
    static Source ItemSource(const activity::Item& item);
    void SelectSource(Source source, bool expanded);
    void SourceList();
    void StepDeck(int side);
    void OpenSource(Source source);
    bool Present(Source source) const;
    const activity::Item* Activity(Source source) const;
    // What the island shows when nothing temporary is on it.
    Content Resting() const;
    void Present(const Content& next, UINT holdMilliseconds);
    // The sources changed: the resting island takes its new shape and neighbours.
    void Rearrange();
    D2D1_RECT_F TargetShape(const Content& of) const;
    // The neighbour circles beside the pill (index 0 right, 1 left), `grown` 0..1 of the way out.
    D2D1_RECT_F Satellite(const D2D1_RECT_F& pill, size_t index, float grown) const;
    D2D1_RECT_F Covered(const D2D1_RECT_F& shape) const;
    bool Step(double seconds);
    void Render();
    void UpdateClocks();
    void UpdateBars();
    void Press(float x, float y);
    void CancelHold();
    POINT heldAt{};
    bool holdArmed = false, longPressed = false;
    bool gestureDown = false;
    Source heldSource;
    std::function<void(const activity::Item&, activity::Control)> probeClock;
    ID2D1Bitmap* Cover(ID2D1DeviceContext* context);
    bool SkipsTrack() const;  // music apps change tracks; browsers and video apps jump ten seconds
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    // IslandMac.cpp
    void DrawCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void DrawSatellite(ID2D1DeviceContext* context, const D2D1_RECT_F& box, Source source, float alpha);
    void DrawLevel(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void DrawMediaCard(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void DrawActivityCard(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void DrawNotice(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void DrawBars(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float high, D2D1_COLOR_F color);

    // IslandPill.cpp: Oriel's pill (IslandPill, the default look): the date and time at rest, each activity on one line
    // with its colour glowing round the edge, and resting the pointer on it opens the day.
    bool pilled = true;
    D2D1_RECT_F PillTarget(const Content& of) const;
    float PillIdleWidth() const;
    std::wstring PillClock() const;
    void RenderPill(ID2D1DeviceContext* context);
    void PillCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void PillNotice(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    D2D1_COLOR_F PillColour(const Content& of);
    float DashboardHeight() const;
    void DrawDashboard(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void ShowDashboard(bool show);
    void PressDashboard(float x, float y);
    bool PillHover(UINT message, WPARAM w, LPARAM l);
    void ArmMinute();
    bool hoverArmed = false;
    int awayTicks = 0;

    // IslandSquircle.cpp
    D2D1_RECT_F SquircleTarget(const Content& of) const;
    // The sources in their fixed order, for the slivers.
    std::vector<Source> Ordered() const;
    // The sliver at the left (-1) or right (1) of the settled pill; false without one.
    bool Sliver(int side, D2D1_RECT_F& box) const;
    void Step_(int side);  // the activity before or after takes the pill
    void ReadTone();
    void RenderSquircle(ID2D1DeviceContext* context);
    D2D1_COLOR_F RimColour(Source source) const;
    void RenderDeck(ID2D1DeviceContext* context);
    D2D1_RECT_F MainCardBox(const D2D1_RECT_F& shape) const;
    float CardHeight(Source source) const;
    size_t DeckHeaders() const;
    bool DeckMotion() const;
    void SquircleCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    std::array<D2D1_RECT_F, 2> CompactWings(const D2D1_RECT_F& box) const;
    void FeatherWing(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float before, float after);
    Com<IUnknown> compactDevice;
    Com<ID2D1LinearGradientBrush> compactMask;
    void SquircleCard(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    bool squircled = false, headlinePoster = false;
    // Timers of its window; the pill's own are in IslandPill.cpp.
    static constexpr UINT_PTR kExpiry = 1, kBars = 2, kClock = 3, kScroll = 9, kHold = 10, kPlayer = 731;
    MediaCard headlinePlayer{{kOutput, kShuffle, kBack, kPlay, kForward, kSeek, kHead, kCover, kRepeat}, kPlayer};
    // Titles wider than their place run back and forth; `scrolls` keeps the picture being redrawn while one does.
    Marquee pillTitle, lineTitle, cardTitle, cardArtist;
    bool scrolls = false;
    void Scroll(ID2D1DeviceContext* context, Marquee& marquee, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box,
                D2D1_COLOR_F color, bool centred);
    // After drawing a card on its design: the places pressed are scaled with it.
    void Enlarge(size_t first, D2D1_POINT_2F from, float scale);
    Content before;           // what the shape is changing from
    int swapDirection = 0;    // a squircle pill changing activity: where the new one comes from
    bool pressed = false;
    D2D1_COLOR_F tone{}, rim{}, accent{};
    IWICBitmapSource* toneOf = nullptr;
    bool toneKnown = false;

    NotificationFeed::Item notice;
    std::function<void(const NotificationFeed::Item&)> openNotice;

    Surface surface;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;
    bool fixedProbe = false;
    bool dashHeld = false;  // a probe keeps the day open without a pointer
    bool probeActivities = false;
    std::vector<activity::Item> activities;
    Source preferred = Source::None;  // brought into the pill by a press
    std::vector<Source> neighbours;
    Com<ID2D1Bitmap> cover;
    unsigned coverVersion = 0;
    HPOWERNOTIFY power = nullptr;
    bool powerSeen = false, onAc = false;
    D2D1_RECT_F from{}, to{}, current{};
    Spring spring;
    double contentAge = 10;    // seconds since the content changed
    double neighbourAge = 10;  // since the neighbours changed
    float levelShown = 0;      // the level pill's fill, 0..100, easing to the value
    Content content;
    std::vector<Spot> spots;
    ULONGLONG clockDue = 0;  // when the next look at the running times is (GetTickCount64), 0 without one
    HHOOK outside = nullptr;
    double renderMs = 0;
    int renderCount = 0;

    void MeasureIslandContent(const size_t& previousHeaders);
    bool RefreshIslandSurface();
    bool UpdateContentKind(WPARAM& wParam);
    void ApplyIslandSetting(LPARAM& lParam);
    bool UpdatePendingMedia();
    bool UpdateWindowPosition(LPARAM& lParam);
    bool ReleaseHeldSource();
    bool HandleAudioEvent(UINT& message, LRESULT& result);
    bool PressIslandItem(float& x, float& y);
    bool ControlIslandMedia(float& x, int& id, D2D1_RECT_F& rect);
    void PressIslandActivity(int& id);
    void InvokeLiveAction(int& id);
    void AnimateIslandSpring(auto& next, bool& same);
    void DrawIslandContent(float& radius, ID2D1DeviceContext*& context);
    void DrawIslandCircle();
    void CacheDeckCaption(auto& cached, auto& format);
    void PaintDeckDepth(ID2D1DeviceContext*& context, const bool& opening, auto& list, float& progress,
        const size_t& count, const float& headerAlpha);
    void RestoreDeckSource(ID2D1DeviceContext*& context, const D2D1_RECT_F& front, auto& shape, auto& source,
        float& opacity, float& offset, bool& actionable);
    bool TrackHeldContent(LPARAM& lParam, const float& scale);
    bool ApplyGestureScale(LPARAM& lParam, const float& scale);
    void BlendLevelColors(ID2D1DeviceContext*& context, float& radius, auto& outline, D2D1_RECT_F& filled,
        auto& inside);
    void DrawLevelTrack(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, D2D1_RECT_F& track, float& height,
        float& radius, float& middle, bool& charge, auto& outline, float& fill);
    void DrawMediaTip(ID2D1DeviceContext*& context, float& row, float& centre, bool& forward);
    void DrawMediaControls(ID2D1DeviceContext*& context, float& y, float& x);
    void DrawActivityShape(ID2D1DeviceContext*& context, const D2D1_RECT_F& shape, auto& item);
    static void CheckIslandThumbnail(auto& check, HWND& cover, auto& island, auto& sample);
    static void CheckCompactIsland(auto& check, HWND& cover, bool& square, auto& island, auto& sample);
    static void CheckQueuedOrder(auto& original, auto& check, HWND& cover);
    void DrawPillContent(ID2D1DeviceContext*& context, float& radius);
    void DrawCompactItem(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, const float& middle, auto& item);
    void DrawDashboardNotes(float& y, const float& gap, auto& tile);
    void DrawDashboardDate(ID2D1DeviceContext*& context, const float& left, const float& right, float& y,
        SYSTEMTIME& now);
    void DrawDashboardWeek(ID2D1DeviceContext*& context, SYSTEMTIME& now, D2D1_RECT_F& week);
    void SelectDashboardAction();
    bool UpdatePillHover(WPARAM& wParam);
    static void CheckBookSymbol(auto& check, auto& view);
    static void CheckDeckCaching(auto& check, auto& fixture, auto& view, RECT& window, const float& scale,
        auto& tap);
    static void MakeNotificationRow(auto& notifications, UINT& i);
    static bool CheckCardOrigin(auto& view);
    static void CheckClockHold(auto& check, auto& view, auto& opened, auto& timer, auto& cameraIsBlack,
        auto& point);
    static bool FinishReferenceReport(bool& passed, auto& checks, auto& original, const bool& oldBand);
    static void CheckClockHit(auto& check, auto& view, RECT& window, const float& scale, auto& tap);
    static void CheckCompactSwipe(auto& check, auto& view, auto& timer, auto& point);
    static bool CheckItemBounds(auto& view, int& id);
    static void SetNotificationAccess(auto& notifications);
    static void CheckRetiredSender(auto& check, auto& notifications, auto& view, RECT& window, const float& scale,
        auto& selected);
    static void PopulateNotifications(auto& notifications, auto& view);
    static void VerifyIslandOrder(auto& check, auto& view, auto& timer);
    void UpdateCurtainBounds(const HMONITOR& monitor, MONITORINFO& info, const bool& black);
    void DrawCurrentSource(ID2D1DeviceContext*& context, auto& now, float& words, float& leaving, float& radius,
        D2D1_COLOR_F& face, auto& draw);
    void DrawSquircleContent(ID2D1DeviceContext*& context, auto& now, auto& what, const D2D1_RECT_F& box,
        float& opacity, const D2D1_RECT_F& within, float& corner);
    void RenderWholeSquircle(ID2D1DeviceContext*& context, auto& now, float& leaving, float& radius, auto& draw);
    std::optional<bool> HandleIslandWindow(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleIslandUpdate(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result);
    static void CheckCompactHost(auto& check, auto& fixture, auto& notifications, auto& view, auto& opened,
        int& commands, auto& command, auto& timer, auto& cameraIsBlack, RECT& window);
    static bool ExerciseIslandFixture(bool& passed, auto& checks, auto& check);
};

}  // namespace otb
