#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "system/MediaSession.h"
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
    std::function<HMONITOR()> monitor;
    std::function<void()> observed, expanding;
    std::function<void()> mediaChanged;  // the media flight looks again
    // The live activities beside it: the room they take from the capsule's, and a note after it is placed again.
    std::function<float(float gap, bool media)> reserve;
    std::function<void()> placed;
    std::function<void()> starting;  // the menu's Clock entry was chosen
    std::function<void()> unfolding, folded;
    // The capsule's place on the dock line, in DIPs at the dock size.
    struct Line {
        bool shown = false;  // live activities may show here
        bool media = false;  // the media capsule is there
        float right = 0, bottom = 0, top = 0, gap = 0;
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
    enum Hot : int { kCapsule = 1, kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, kFold, kArt };
    struct Box {
        float x = 0, y = 0, w = 0, h = 0;
    };

    void Refresh();
    void SetExpanded(bool value);
    Box Fit(bool open) const;
    void Retarget(const Box& box);
    void Place();
    void Paint();
    void DrawReference(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, D2D1_COLOR_F ink);
    void DrawReferenceWave(ID2D1DeviceContext* context, const D2D1_RECT_F& shape);
    float Corner() const { return 22.f; }
    void RetireReference();
    void UpdateActivity();
    void WatchOrder(bool watch);
    void KeepAbove();
    static void CALLBACK ForegroundEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);
    static constexpr UINT kOrderMessage = WM_APP + 156;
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
    // ArtworkPalette.Glass of the cover: the bar's own glass (tone at 220, fading to 78 % of it).
    IWICBitmapSource* paletteOf = nullptr;
    D2D1_COLOR_F tone{};
    bool toneKnown = false;
    bool referenceStyle = false;
    float referenceWidth = 164;
    D2D1_COLOR_F waveTone{};
    Com<IUnknown> referenceDevice;
    Com<ID2D1SolidColorBrush> waveBrushes[3];
    Com<ID2D1RoundedRectangleGeometry> bodyClip;
    D2D1_RECT_F clipBounds{};
    std::function<void(int)> probeCommand;
    std::function<void(const std::wstring&)> probeOpenMedia;
    std::function<float()> dockStart, dockTop;
    bool shown = false, expanded = false, probe = false, largeCover = false;
    bool concealed = false;
    bool displayAllowed = true;
    bool enabled = false;  // ShowNowBar, and a style with room for it
    bool sideCapsule = false;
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
    bool moving = false;
    float compactFade = 1, playerFade = 0;  // the capsule's words and the player's content
    float compactFrom = 1, playerFrom = 0;
    double fadeAt = 0;
    int down = 0;
    struct Spot { D2D1_RECT_F rect; int id; };
    std::vector<Spot> spots;
    bool seeking = false;
    HHOOK outside = nullptr;
    HWINEVENTHOOK orderHook = nullptr;
    bool orderPosted = false;
};

}  // namespace otb
