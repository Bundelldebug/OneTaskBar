#pragma once
#include <optional>
#include "ui/WaveReel.h"
#include "custom/Rubber.h"
#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "system/MediaSession.h"
#include "settings/PrefSpecs.h"
#include "ui/MediaCard.h"

namespace otb {

class AudioWatcher;
class Surface;
class ActivityOrigin;
class DetailPanel;
struct Bud;

// The Now Bar (C# NowBar, bottom dock, non-Fluid): while something plays, a 44-high capsule on the dock's line 12 in
// from the left (NowBarLayout.Fit: 132 wide or the title + 64, at most up to 24 before the start piece) with the cover
// (28, radius 8) and the title; a press springs it open into the player above it (400 wide, 130 high, or the cover +
// 178 with the large cover option), the same media card as quick settings; a press elsewhere or Escape folds it.
// It follows the C# settings ShowNowBar and NowBarLargeCover.
class NowBar {
public:
    // `dockStart` / `dockTop`: where the dock's start piece begins and its top (DIPs), read each time it is placed.
    NowBar(std::function<float()> dockStart, std::function<float()> dockTop, NowBar* shared = nullptr);
    ~NowBar();
    // The output key: the sound page.
    std::function<void()> openSound;
    std::function<void(const Bud&)> openOutput;
    // The right-click menu's "전체화면 미디어".
    std::function<void()> openFullscreen;
    std::function<void(float)> spaceChanged;
    // Custom MediaBesideTray: the resting capsule at 76 % inside the dock's status capsule. `insideLeft` gives the
    // status capsule's left edge (monitor DIPs, <0 for none); `insideChanged` tells the dock the room it needs.
    std::function<float()> insideLeft;
    std::function<void(float)> insideChanged;
    // The dock moved its status capsule: the resting capsule follows.
    void Follow() {
        if (!shown || expanded || !(inside || (freeSpan && freeSpan(spanLeft, spanRight)))) return;
        Retarget(Fit(false));
        if (inside) Raise();
    }
    // the media capsule over the dock's status window (both topmost; the later raised wins).
    void Raise();
    // with the apps at the left, the free span between them and the status capsule (monitor DIPs); false otherwise.
    std::function<bool(float&, float&)> freeSpan;
    std::function<float()> statusWide;  // the status capsule's width at the dock's size
    // the media gives its place to another item; a drag or the wheel asks
    // for the next (1) or previous (-1); the dots under the bar (how many, which).
    std::function<bool()> yielded;
    // the capsule moved (each frame of its movement), so the chips after it follow.
    std::function<void()> moved;
    // the capsule's place in the row, given by the chips (-1: none); a reorder drag of the capsule and
    // its end; the capsule goes to its (new) place.
    std::function<float()> slot;
    // folded to a round (the cover with its progress ring), as the chips decide (NowBarRound, not leftmost).
    std::function<bool()> round;
    std::function<void(float)> dragging;
    std::function<void()> dragged;
    std::function<bool()> canDrag;
    void Replace();
    // Reload again in 350 ms (one timer: repeated asks keep pushing it back).
    void ReloadSoon();
    void Unfade();  // the leaving fade undone
    bool Opened() const { return expanded; }
    float CompactWidth() const { return FitAlone(false).w; }
    bool Stacking() const { return stackDots && stackDots().first > 0; }
    std::function<void(int, bool)> switchTo;
    std::function<std::pair<int, int>()> stackDots;
    std::function<float()> dotsAlpha;  // 1 just after a turn, fading to 0
    // Reuse the current OS session for optional bar widgets, even when the Now Bar itself is hidden.
    const MediaSession::State& WidgetMedia() const { return media; }
    void WidgetPlayPause() { if (session && media.active && media.canPlay) session->PlayPause(); }
    // There is media to show (whether or not it gives its place away).
    bool MediaWanted() const { return enabled && media.active && !concealed; }
    // Opens the player (a press on its room in the status capsule).
    void Open() { SetExpanded(true); }
    std::function<HMONITOR()> monitor;
    std::function<void()> observed, expanding;
    std::function<void()> widgetMediaChanged;
    std::function<void()> mediaChanged;  // the media flight looks again
    // The live activities beside it: the room they take from the capsule's, and a note after it is placed again.
    std::function<float(float gap, float media)> reserve;  // media: the length it wants, 0 without it
    std::function<void()> placed;
    std::function<void()> starting;  // the menu's Clock entry was chosen
    std::function<void()> unfolding, folded;
    // The capsule's place on the dock line, in DIPs at the dock size.
    struct Line {
        bool shown = false;  // live activities may show here
        bool media = false;  // the media capsule is there
        float right = 0, bottom = 0, top = 0, gap = 0;
        // where chips without the media capsule start, and whether they are centred in `gap` from there
        // (the free span when the apps sit at the left, or the media is in the status capsule).
        float origin = -1;
        bool centre = false;
        float middle = -1;  // the x everything centres on (the screen's middle, or the room's)
        float roomLeft = -1, roomRight = -1, mediaWidth = 0;
    };
    Line DockLine() const;
    HWND Handle() const;
    bool Expanded() const { return expanded; }
    bool Active() const { return media.active; }
    bool Playing() const { return media.playing; }
    // The app whose media shows, empty without one.
    std::wstring PlayingApp() const { return media.active ? media.appId : std::wstring(); }
    // The resting capsule in screen pixels, for a window flying into it; false while it is not one.
    bool FlightTarget(HMONITOR on, RECT& rect) const;
    // C# MediaCapsulePose: the capsule gives a little as the window from `source` arrives; below 0 it lets go.
    void FlightBump(double progress, POINT source);
    // --panel-probe: plays the sample track, then opens.
    void ProbeShow(bool open, bool cover = true);
    void ProbeOutput();
    static bool CheckOrder();
    static bool CheckReference();
    // Its settings changed.
    void Reload() { Refresh(); }
    void SetDisplayAllowed(bool allowed) {
        if (displayAllowed == allowed) return;
        displayAllowed = allowed;
        Refresh();
    }
    // Folds the open player (another surface takes the screen).
    void Fold() {
        if (expanded) SetExpanded(false);
        if (folded) folded();
    }
    // Away while something covers the whole screen or the Windows taskbar is shown.
    void Conceal(bool away) {
        concealed = away;
        Refresh();
    }

private:
    friend class DockDisplays;
    friend class DetailPanel;
    Bud OutputOrigin();
    std::unique_ptr<ActivityOrigin> outputOrigin;
    enum Hot : int { kCapsule = 1, kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, kFold, kArt, kMiniPrevious = 900, kMiniPlay, kMiniNext };
    struct Box {
        float x = 0, y = 0, w = 0, h = 0;
    };

    void Refresh();
    void SetExpanded(bool value);
    Box Fit(bool open) const;
    Box FitAlone(bool open) const;  // Fit without the place the chips give it
    bool ringTimer = false;          // the round's progress ring is redrawn every second while playing
    int waveFrames = 0;              // the key of the cover wave's frames
    MediaSession::State heldMedia;   // the last playing track, kept through a pause between tracks
    unsigned long long inactiveSince = 0;
    void Retarget(const Box& box, bool bouncy = false);
    bool bouncy = false;  // this movement settles with a little bounce (a new place in the row)
    void Place();
    void Paint();
    void DrawReference(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, D2D1_COLOR_F ink);
    // At rest while something plays: the wave and a long title are pictures that only move (StepSprites). False when the
    // capsule has to be drawn.
    bool Settled() const;
    // Folded in its place with nothing coming, going or changing colour.
    bool Rests() const;
    // At rest without a wave: only a long title moves, as a picture (kTitleTimer).
    bool TitleRests() const;
    D2D1_RECT_F ReferenceShape(const D2D1_RECT_F& shape) const;
    bool StepSprites();
    void HideSprites();
    WaveReel reel;
    bool reelShows = false;
    void DrawReferenceWave(ID2D1DeviceContext* context, const D2D1_RECT_F& shape);
    float Corner() const { return current.h < 44 ? current.h / 2 : 22.f; }
    void RetireReference();
    // draws once at the end of the frame however many of its springs asked (and places it first if any did).
    void FrameDraw(bool place);
    bool framePlace = false;
    void UpdateActivity();
    void WatchOrder(bool watch);
    void KeepAbove();
    static void CALLBACK ForegroundEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static constexpr UINT kOrderMessage = WM_APP + 156, kOutsideMessage = WM_APP + 99;
    MONITORINFO Screen() const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    std::unique_ptr<Surface> surface;
    std::shared_ptr<MediaSession> session;
    NowBar* sourceBar = nullptr;
    std::unique_ptr<AudioWatcher> audio;
    MediaSession::State media;
    MediaCard player{{kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, kFold, kArt}, 2};
    Marquee capsuleTitle;
    bool titleTimer = false;
    // Timers of its window; 2 is the player's.
    static constexpr UINT_PTR kTitleTimer = 3, kRingTimer = 4, kTrackTimer = 5, kRoomTimer = 6, kRestTimer = 7, kAwayTimer = 8;
    // ArtworkPalette.Glass of the cover: the bar's own glass (tone at 220, fading to 78 % of it).
    IWICBitmapSource* paletteOf = nullptr;
    D2D1_COLOR_F tone{};
    bool toneKnown = false;
    bool referenceStyle = false, headlineStyle = false;
    float referenceWidth = 164;
    D2D1_COLOR_F waveTone{};
    Com<IUnknown> referenceDevice;
    Com<ID2D1SolidColorBrush> waveBrushes[3];
    Com<ID2D1RoundedRectangleGeometry> bodyClip;
    D2D1_RECT_F clipBounds{};
    std::function<void(int)> probeCommand;
    std::function<void(const std::wstring&)> probeOpenMedia;
    // a new cover's glass colour comes in over the wave's time (from the colour on screen then).
    D2D1_COLOR_F toneFrom{}, toneTo{};
    double toneAt = -1;
    std::function<float()> dockStart, dockTop;
    bool shown = false, expanded = false, probe = false, largeCover = false;
    bool concealed = false;
    bool displayAllowed = true;
    bool enabled = false;  // ShowNowBar, and a style with room for it
    bool sideCapsule = false;
    bool inside = false;  // in the status capsule
    mutable float spanLeft = -1, spanRight = -1;
    float insideWidth = 0;
    char activity = 0;
    double activityTime = 0;
    float waveAmount = 0;
    // The shape: it springs (critically damped, omega 36) from `from` to `target`; the window holds both outlines.
    Box current, from, target, host;
    Box rest;  // the capsule's own place while a flight stretches it
    bool receiving = false;
    double springTime = 0;
    // The Fluid light that runs along the capsule for a new track (0..1).
    std::wstring swept;
    unsigned long long sweepFrom = 0;
    float sweep = 1;
    // A new track sharpens into the folded capsule out of a blur (Oriel's pill, about .22 s).
    std::wstring swapped;
    unsigned long long swapFrom = 0;
    float swap = 1;
    bool moving = false;
    float compactFade = 1, playerFade = 0;  // the capsule's words and the player's content
    float compactFrom = 1, playerFrom = 0;
    double fadeAt = 0;
    int down = 0;
    struct Spot { D2D1_RECT_F rect; int id; };
    std::vector<Spot> spots;
    std::vector<Spot> miniKeys;
    custom::Rubber rubber;       // the held capsule's pull
    bool reorderDrag = false;    // the held capsule is being moved to another place
    bool outlined = true;        // NowBarOutline
    float mediaWidth = float(prefs::kMediaWidth.fallback);  // NowBarMediaWidth
    bool widthChosen = false;    // that width is used, not the title's
    float FoldedWidth() const;
    std::wstring TransportTitle() const;
    // The length the folded capsule needs to show this title whole.
    mutable std::wstring measuredTitle, measuredArtist;
    mutable float titleNeeds = 0;
    mutable bool titleMeasured = false;
    // the capsule leaving (it draws in and closes before the window goes).
    bool leavingMedia = false, leaveDone = false;
    double leaveTime = 0;
    Box leaveFrom;  // the capsule's small media keys, in this paint
    bool seeking = false;
    // Oriel: resting the pointer on the capsule opens the player, and moving away folds what the rest opened.
    bool hoverOpen = true;       // NowBarHoverOpen
    bool hoverOpened = false;    // the open player came from a rest, not a press
    bool tracking = false;       // TrackMouseEvent asked for WM_MOUSELEAVE
    HHOOK outside = nullptr;
    HWINEVENTHOOK orderHook = nullptr;
    bool orderPosted = false;

    NowBar::Box FitPopupCover(bool& open, MONITORINFO& info, float& scale, float& screenWidth, float& zoom) const;
    void UpdateDeparture();
    void MeasureFoldedBox();
    void StopBarMotion();
    void RefreshSampleMedia(auto& settings);
    void ResolveMediaBesideTray(auto& settings, bool& wanted);
    void NotifyMediaChange();
    NowBar::Line ComputeDockLine(auto& line, float& zoom, float& screenWidth) const;
    bool RetargetExpansion(auto& spring, double& across, double& t, double& down);
    void ShapeGlow(D2D1_RECT_F& shape, auto& carved, ID2D1DeviceContext*& context);
    void ReadCoverPalette();
    void ApplyShapeTone(D2D1_RECT_F& shape, const float& corner);
    void DrawFoldingShape(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context,
        D2D1_MATRIX_3X2_F& unscaled, D2D1_RECT_F& realShape, bool& shrunk);
    void DrawPlaybackRing(ID2D1DeviceContext*& context, float& centerY, float& coverX);
    void DrawRoundedCover(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, bool& side,
        float& centerY, float& left, bool& circle);
    void StepCoverSwap();
    void DrawTransportTitle(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context,
        D2D1_RECT_F& realShape, bool& shrunk, bool& side, float& centerY, float& left);
    void DrawPageDots(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, ID2D1DeviceContext*& context);
    void DrawSideShape(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context);
    void ApplyShapeClip(const float& swapEase, const float& compactBlur, const float& playerBlur, float& scale,
        D2D1_RECT_F& shape, std::wstring& device, const float& corner, const D2D1_COLOR_F& light,
        ID2D1DeviceContext*& context);
    void DrawCurrentSurface();
    void PaintSurface(const std::optional<D2D1_RECT_F>& part);
    void ToggleSessionExpansion(int& id);
    bool TrackDragResistance(float& x);
    void UpdateStackDrag(float& scale);
    bool ResolveExpandedBounds();
    bool ShowMediaMenu(auto& hit);
    bool OpenOutputPicker();
    bool UpdateBarPosition(LPARAM& lParam);
    void BeginMediaPress(auto& hit);
    static void CheckAnimatedExpansion(auto& record, HWND& cover, auto& inspect, auto& bar, RECT& opened);
    static void SampleCoverPhase(auto& diagnostics, HWND& cover, const wchar_t*& phase, HWND& bar, bool& positioned,
        DWORD& error);
    static void CheckInitialCover(auto& record, HWND& cover, auto& inspect, auto& bar, RECT& before);
    static void CheckCompactCanvas(auto& record, HWND& cover, auto& inspect);
    static void CheckInterruptedOpen(auto& check, auto& bar, const float& width, auto& capture, auto& commands,
        auto& click, int& opened);
    static void CheckInteractiveMotion(auto& check);
    static bool SetReferenceStyle(bool& passed, double& paintCpuUs, double& paintWallUs, auto& checks, auto& check,
        auto& original);
    static std::vector<COLORREF> CaptureReferenceOrigin(auto& bar);
    static bool MeasureReferenceBox(auto& bar, int& id);
    static void SetBarFixture(auto& check, auto& original);
    static void CheckExpansionState(auto& check, auto& bar, const float& width, auto& capture, int& opened);
    static void CheckTitleCenter(double& paintCpuUs, double& paintWallUs, auto& check, auto& bar);
    static void CheckRibbonResume(auto& check, auto& bar, auto& capture);
    static void CheckUnsupportedAction(auto& check, auto& bar, auto& click);
    static void CheckReel(auto& check, auto& bar, auto& capture);
    static void CheckPausedPixels(auto& check, auto& wavePixels, auto& capture, auto& playingPixels);
    static void PlaceReferenceBar(auto& check, MONITORINFO& info, auto& bar);
    static void CheckPlayingRibbon(auto& check, auto& bar, const float& width);
    std::optional<bool> HandleWindowEvents(UINT& message, LPARAM& lParam, LRESULT& result, auto& hit);
    std::optional<bool> HandleMediaPress(UINT& message, float& x, float& y, float& scale, auto& hit);
    std::optional<bool> HandleMediaMove(UINT& message, WPARAM& wParam, float& x, auto& hit);
    std::optional<bool> HandleMediaRelease(UINT& message, float& x, auto& hit);
    std::optional<bool> HandleMediaTimer(UINT& message, WPARAM& wParam);
    static void CheckHeadline(auto& check, auto& bar, const auto& cover, auto& capture);
    static void CheckWidthSetting(auto& check, auto& bar, const std::wstring& lengthy, auto& capture);
    static void CheckHeadlineTitle(auto& check, auto& bar, auto& capture);
    static int TitlePixels(auto& bar, float top, float bottom);
    static void ExerciseRibbonFrames(double& paintCpuUs, double& paintWallUs, auto& check, auto& bar,
        const float& width, auto& wavePixels, auto& capture);
};

}  // namespace otb
