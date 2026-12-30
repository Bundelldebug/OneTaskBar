#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "core/Com.h"
#include "gfx/Colours.h"
#include "gfx/Graphics.h"
#include "system/MediaSession.h"
#include "ui/Marquee.h"
#include "ui/MediaLogo.h"

namespace otb {

// The modern dense MediaPlayerView (MediaPlayerModern, CompactMedia, no poster), as quick settings' 4 x 2 widget and
// the notification centre show it: the cover under its ArtworkPalette tone, the output route with its key, the centred
// "title · artist" with the app's logo, the MediaWave timeline with the times, shuffle and previous / play / next.
// The host owns the window: it registers the keys through `press` / `spot`, forwards pointer messages for seeking and
// the wave timer, and runs the commands the card returns.
// Where a playing app's window comes out of when its cover is pressed (the live activity, else the pointer), in screen
// pixels; false when the media window animation is off.
inline std::function<bool(const std::wstring& appId, HMONITOR on, RECT& from)> mediaArrivalFrom;

class MediaCard {
public:
    struct Ids {
        int output, shuffle, previous, play, next, seek;
        int fold = 0;  // MediaPlayerView's fold key (the Now Bar), none when 0
        int art = 0;   // ArtworkButton: the large cover, else the title line; opens the playing app
        int repeat = 0;
    };
    struct Hooks {
        std::function<void(int id, const D2D1_RECT_F& rect, const std::function<void()>& body)> press;
        std::function<void(int id, const D2D1_RECT_F& rect)> spot;
        // The window, while the card stands in it at full strength with nothing drawn over it, cut or fading: what never
        // rests in the card (the wave, a running title) is then a picture of its own that moves with the display's
        // frames, and the window is drawn again only for what else changes.
        Surface* over = nullptr;
    };

    ~MediaCard();
    MediaCard(const MediaCard&) = delete;
    MediaCard& operator=(const MediaCard&) = delete;
    MediaCard(Ids ids, UINT_PTR timer) : ids(ids), timer(timer) {}

    void SetExtraKeys(int art,int repeat){ids.art=art;ids.repeat=repeat;}
    void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, const MediaSession::State& media, const std::wstring& output, float dpiScale,
              const Hooks& hooks, bool column = false);
    // PillSlider.UpdateWaveClock: grows the wave in over .26 s while the card shows a playing track and lets it settle
    // after; a 33 ms timer on `window` (the card's WaveInterval) runs while it moves. Call when what shows changes.
    void Update(HWND window, bool shown, const MediaSession::State& media);
    // The host hides: the timer goes, and the next Update starts it afresh.
    void Stop(HWND window);
    // The timer: steps the wave; true when the host should draw again.
    bool Lifted() const { return lifted; }
    bool Tick(HWND window, bool shown, const MediaSession::State& media);
    // A fresh opening: the wave starts flat, and in the Fluid UI the card arrives `delay` seconds from now.
    void Reset(double delay = 0);
    // Fluid: the ring goes through the card making it, ends as the play key, and the side keys come out of that
    // (the Now Bar player).
    bool ringed = false;
    // --panel-probe: the C# media9 check's sample track.
    static MediaSession::State Sample();
    static bool CheckArtwork();
    static constexpr float kWaveCover = 144 / 255.f;  // of the wave's strongest layers
    static void CheckPictures(auto& record);
    // The keys: true for those the playing app allows; Run carries out shuffle / previous / play / next.
    bool Enabled(int id, const MediaSession::State& media) const;
    // ArtworkButton works with a playing app known and its cover shown.
    static bool CanOpen(const MediaSession::State& media) { return media.active && media.cover && !media.appId.empty(); }
    // OpenMediaApplication: the app by its AppUserModelID; an executable name only through a catalog entry of that name.
    static void OpenApp(const std::wstring& appId);
    // Whether a window belongs to the app a media session names (OpenApp's rule).
    static bool Plays(HWND window, const std::wstring& appId);
    static bool Plays(const std::vector<HWND>& windows, const std::wstring& appId);  // any of them
    bool Run(int id, MediaSession* session) const;
    // Seeking: a press on the timeline starts it, moves follow, the release seeks and holds the place for a second.
    bool Down(float x, float y, const MediaSession::State& media);
    void Move(float x);
    void Up(float x, MediaSession* session);
    bool Seeking() const { return seeking; }
    void CancelSeek() { seeking = false; }
    // MediaPlayerView.SetPoster: the large cover's edge (0 or under 120: none); with a cover the card is the poster player.
    // The UI 8.5 condensed MediaPlayerView in `rect` (a 4-wide card, 152 high while something plays, 48 for the idle row):
    // the output route, the 32 cover with the title and artist, a slim seek bar with the times, previous / play / next.
    void DrawClassic(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const MediaSession::State& media, const std::wstring& output, const Hooks& hooks);
    void SetPoster(float edge, bool surface = true) { posterEdge = edge; posterSurface = surface; }
    // ArtworkPalette.PlayerSurface over `rect` at `opacity` (nothing without a cover).
    void DrawSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, const MediaSession::State& media, float opacity);
    // The cover as a bitmap of `context` (after Draw or DrawSurface), null without one.
    ID2D1Bitmap* Cover() const { return coverBitmap.Get(); }
    UINT_PTR Timer() const { return timer; }
    // the cover's progress colour (the seek bar's), white without a cover.
    D2D1_COLOR_F Tone() const { return coverBitmap ? progressColor : D2D1::ColorF(colour::kWhite, 1); }
    // a new cover comes in as a wave from `origin` (the cover's place): what it has passed shows the new
    // surface. Only where the owner keeps painting while Rippling() (the Now Bar); elsewhere it changes at once.
    void EnableRipple(bool on) { rippleOn = on; }
    void SetRippleOrigin(D2D1_POINT_2F at) { rippleOrigin = at; }
    bool Rippling() const;
    static inline unsigned wavesDrawn = 0;  // (checks)

private:
    double SeekValue(const MediaSession::State& media) const;
    void PrepareArtwork(ID2D1DeviceContext* context, const MediaSession::State& media);
    void ClearArtwork();
    void DrawWave(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled);
    void DrawMoving(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled);
    // How often the timer comes: not at all, at the pace a card has that is drawn with its window, or each frame.
    enum class Pace { Still, Slow, Quick, Frames };
    void Run(Pace next);
    bool StepPictures(const MediaSession::State& media);  // false: no picture could be made
    void Rejoin();
    std::wstring Elapsed(const MediaSession::State& media, double value) const;

    Ids ids;
    UINT_PTR timer;
    MediaLogo appLogo;
    Com<ID2D1Bitmap> coverBitmap;
    Com<IWICBitmapSource> coverSource;
    Com<IUnknown> coverDevice;
    Com<ID2D1LinearGradientBrush> coverTint;
    Com<ID2D1RoundedRectangleGeometry> coverShape;
    D2D1_RECT_F coverBounds{};
    float coverCorner = -1;
    unsigned artworkBuilds = 0;
    D2D1_COLOR_F progressColor{}, toneColor{};
    bool rippleOn = false;
    D2D1_POINT_2F rippleOrigin{-1, -1};
    double rippleAt = -1;
    Com<ID2D1Bitmap> oldBitmap;
    D2D1_COLOR_F oldTone{};
    void DrawArtworkSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, ID2D1Bitmap* bitmap, D2D1_COLOR_F tone);
    void DrawRippleSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, float opacity);
    Pace pace = Pace::Still;
    bool seeking = false;
    // The wave and the titles as pictures over `carrier`, where the last drawing left room for them.
    Sprite wavePicture;
    Surface* carrier = nullptr;
    Surface::Spot stageSpot, pictureSpot;
    D2D1_RECT_F pictureBar{};
    std::shared_ptr<std::function<void()>> gone;
    bool lifted = false, seekable = false;
    int rested = 0;  // slow steps since the card last stood elsewhere
    std::wstring drawnTime;
    double waveStrength = 0, waveFrom = 0, waveTarget = 0, waveAt = 0;
    double waveStart = 0;
    ULONGLONG seekUntil = 0;
    D2D1_RECT_F seekRect{};
    double seekShown = 0;
    float posterEdge = 0, pictureScale = 0;
    bool posterSurface = true;
    // The long titles that scroll; they share the wave's timer.
    Marquee titleLine, artistLine;
    HWND host = nullptr;
    bool scrolls = false;
    // The Fluid arrival: when it began (seconds, FrameClock::Milliseconds), the track it showed, and the quick timer it needs.
    double arriveAt = 0;
    std::wstring track;
    bool fast = false;

    static void RenderArtworkFixture(auto& record, auto& a, auto& player, auto& state);
    static bool CheckLargeArtwork(auto& checks, bool& passed, auto& record, auto& b, auto& a);
    void DrawCoverSymbol(ID2D1DeviceContext*& context, auto& media, D2D1_COLOR_F& ink, auto& logo, D2D1_RECT_F& cover);
    void PrepareWave(bool& arriving);
    void DrawTimelineLeg(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, double& since, auto& stage, float& centerY,
        float& big, float& mid);
    void DrawFoldKey(ID2D1DeviceContext*& context, auto& hooks, D2D1_COLOR_F& ink, D2D1_RECT_F& foldKey);
    void DrawStillCover(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, auto& media, auto& hooks, double& since,
        auto& stage, D2D1_COLOR_F& ink, bool& poster, auto& logo, D2D1_RECT_F& foldKey, bool& making);
    void SelectPlayerTone(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner);
    void PreparePosterSurface(float& height, bool& poster, float& small, float& big, float& gap, float& keyGlyph);
    void DrawSmallCover(ID2D1DeviceContext*& context, float& big, float& centerY, float& small, float& mid, float& parted,
        float& reach);
    struct PlayerFrame;
    struct PlayerRows;
    void DrawColumnPoster(PlayerFrame& frame, const PlayerRows& rows, ID2D1Bitmap* logo, D2D1_RECT_F& foldKey);
    void DrawTrackTitle(PlayerFrame& frame, const PlayerRows& rows, auto& revealed, ID2D1Bitmap* logo);
    void CalculateRowHeights(const D2D1_RECT_F& rect, float height, PlayerRows& rows);
    void DrawMediaBackground(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, float& corner, auto& media);
    void SetRowPositions(const D2D1_RECT_F& rect, PlayerRows& rows);
    void DrawTransportFace(ID2D1DeviceContext*& context, float& centerY, auto& face, float& centerX, float& size, bool& selected,
        bool& round, D2D1_RECT_F& box, float& alpha);
    bool RevealControl(ID2D1DeviceContext*& context, bool& making, float& shown, auto& body);
    void DrawTransportKeys(auto& media, auto& stage, auto& born, float& small, float& keyGlyph, float& mid, auto& key,
        float& reach);
    void DrawTimeLabels(ID2D1DeviceContext*& context, auto& stage, D2D1_COLOR_F& ink, float& left, float& width,
        float& right, auto& born, std::wstring& elapsed, std::wstring& total, float& timesTop);
    void MeasureTimeline(PlayerFrame& frame, const PlayerRows& rows, D2D1_RECT_F& foldKey);
    void DrawRippleShape(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, double& since);
    void DrawClassicRoute(ID2D1DeviceContext*& context, auto& media, auto& hooks, float& left, float& right,
        auto& brush, D2D1_COLOR_F& ink, D2D1_COLOR_F& muted, float& y);
    void DrawClassicControl(ID2D1DeviceContext*& context, auto& media, auto& hooks, auto& brush, D2D1_COLOR_F& ink,
        float& centerY, int& id, float& x, const char*& glyph, bool& circle);
    void DrawPlaybackActions(PlayerFrame& frame, PlayerRows& rows, auto& stage, bool making, auto& born);
    void DrawOutputAndTimeline(PlayerFrame& frame, PlayerRows& rows, const std::wstring& deviceName,
        auto& stage, auto& revealed, ID2D1Bitmap* logo, D2D1_RECT_F& foldKey, auto& born);
    void LayoutPlayerRows(const PlayerFrame& frame, PlayerRows& rows);
    void PaintPlayerRows(PlayerFrame& frame, const std::wstring& deviceName, auto& stage, auto& revealed);
};

}  // namespace otb
