#pragma once
#include <optional>
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "core/Com.h"
#include "desktop/Wallpaper.h"
#include "desktop/FullscreenTiles.h"
#include "desktop/FullscreenCorners.h"
#include "gfx/Graphics.h"
#include "ui/FluidLook.h"
#include "ui/MediaCard.h"
#include "ui/CompanionFeed.h"
#include "system/AudioWatcher.h"
#include "system/MediaSession.h"

namespace otb {

class Surface;

// C# FullscreenMedia: a fullscreen desktop media surface. Open: the wallpaper under the cover's tone, the clock and the
// live activity's player (MediaCard with the large cover), enlarged. Folded (a press on the cover): the undimmed wallpaper, a larger clock and a pill with the
// small cover and play / next. A close key, a separate PC lock key, Space and the arrow keys; Escape closes.
class FullscreenMedia {
public:
    FullscreenMedia();
    ~FullscreenMedia();
    // On the monitor of `over` (the primary one when null).
    void Open(HWND over);
    void Close();
    // As the close key does: under the Fluid UI the sheet sinks back first.
    void Leave();
    bool Visible() const;
    // --panel-probe: the C# sample track instead of the playing one; `folded` shows the pill.
    void Probe(bool folded, bool covered = true);
    void ProbeViewport(float width, float height);
    static bool CheckActivityHub(std::string& report);
    // --fullscreen-test filming: folds or opens with its motion.
    void ProbeAim(bool folded) { Aim(folded); }
    void ProbeEditing();
    void ProbeAppPicker();
    void ProbeTilePicker() { tiles.ProbePicker(); }
    std::string CheckEdits() { return tiles.CheckEdits(); }
    std::function<void(const std::wstring&)> invokeAction;
    std::function<void()> openSearch;
    // The player's output key.
    std::function<void()> openSound;

private:
    enum Hot : int { kNone, kClose, kLock, kCover, kPrevious, kPlay, kNext, kShuffle, kSeek, kFold, kOutput, kRepeat };
    struct Spot {
        D2D1_RECT_F rect;
        int id;
    };

    void Read();
    void Paint();
    void PrepareBackdrop(ID2D1DeviceContext* context);
    void RefreshHub();
    void HubMotion();
    void DrawHub(ID2D1DeviceContext* context,const D2D1_RECT_F& bounds,bool wide,float alpha);
    bool HubPress(int id);
    std::vector<companion::Row> hubRows;
    bool hubEnabled = true, hubWatching = false;
    size_t hubOffset = 0, hubPageSize = 1;
    std::wstring hubSelected;
    std::vector<activity::Item> liveItems;
    std::wstring pillKey;
    D2D1_RECT_F pillBounds{};
    float pillStartX = 0, pillStartY = 0, pillShift = 0, pillExpand = 0, pillFrom = 0;
    bool pillHeld = false, pillOpen = false;
    ULONGLONG pillTime = 0;
    void TurnPill(int direction);
    bool PillInput(UINT message, float x, float y);
    bool DrawStack(ID2D1DeviceContext* context, D2D1_RECT_F& pill, float progress);
    void AnimatePill(bool expand, float shift);
    void StepPill();
    void PillPress(int id);
    ULONGLONG hubSince = 0, hubRefreshed = 0;
    void Aim(bool folded);
    // The player's wave and marquee run only while it is open.
    void Pace();
    bool Step(double seconds);
    // The Fluid arrival and departure: the sheet that rises from the bottom edge and what rides on it.
    void Rise();
    fluid_look::Sheet Outline() const;
    float Stage(double from, double length) const;  // 0..1 for a piece arriving `from` seconds in
    void Press(int id);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int Hit(float x, float y) const;

    std::unique_ptr<Surface> surface;
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;
    Wallpaper wallpaper;
    Com<ID2D1Bitmap> backdrop, frostedBackdrop, cover;
    bool blurWallpaper = true;
    IWICBitmapSource* coverOf = nullptr;
    D2D1_COLOR_F tone{}, capsuleTone{};
    bool capsuleDarkInk = false;
    std::vector<Spot> spots;
    FullscreenTiles tiles;
    FullscreenCorners corners;
    std::wstring pendingAction;
    StartTile pendingApp;
    // 1 open (large cover), 0 folded; it springs between them.
    double open = 1, speed = 0, target = 1;
    float width = 0, height = 0;
    float clockScale = 1;
    bool probe = false, seeking = false;
    // The live activity's player (NowBar), drawn at `playerZoom` from `playerAt`.
    MediaCard player{{kOutput, kShuffle, kPrevious, kPlay, kNext, kSeek, kFold, kCover, kRepeat}, 2};
    std::unique_ptr<AudioWatcher> audio;
    std::wstring device;
    D2D1_POINT_2F playerAt{};
    float playerZoom = 1;
    int down = kNone;
    static constexpr double kArrive = .75, kDepart = .3;
    // Seconds since the sheet began to rise, and since it began to sink (-1 while it stays).
    double since = kArrive, depart = -1;

    void DrawZoomLayer(float& openProgress, ID2D1DeviceContext*& context, bool& poster, float& tall, float& zoom, D2D1_RECT_F& big,
        D2D1_RECT_F& card, float& cardRound, float& shownPlayer);
    void DrawGlassCard(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& card, float& cardRound,
        float& turn);
    D2D1_POINT_2F DrawChannelFace(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, float& turn, D2D1_POINT_2F& from,
        D2D1_POINT_2F& end, float& radius, float& head, float& alpha);
    void DrawMediaCover(ID2D1DeviceContext*& context);
    void DrawPlaybackPill(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, auto& words, D2D1_RECT_F& pill, float& turn);
    void DrawHeaderTransition(bool& arriving, ID2D1DeviceContext*& context, double& from, auto& body);
    void DrawCloseAndLock(float& openProgress, bool& fluid, bool& arriving, bool& sheeted, ID2D1DeviceContext*& context, auto& sheet,
        auto& outline, D2D1_COLOR_F& ink);
    void DrawRoundedArt(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& art, float& round, float& turn,
        float& flying);
    D2D1_COLOR_F DrawExpandedMedia(float& openProgress, bool& fluid, float& alpha);
    void DrawZoomPill(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, auto& words, auto& ride, bool& poster,
        float& tall, float& zoom, D2D1_RECT_F& big, D2D1_RECT_F& pill);
    void FillBackdrop(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& all);
    bool DrawSheetOutline(ID2D1DeviceContext*& context, auto& sheet, auto& outline);
    void DrawSideArea(float& openProgress, ID2D1DeviceContext*& context, auto& ride, const bool& hub, const bool& side,
        const float& rail);
    void DrawFoldedDate(float& openProgress, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& ride, auto& time,
        std::wstring& date, bool& reference, float& foldedTop, float& size, float& line);
    void HandleOutputDevice();
    bool HandleTileCommand();
    bool HandleMediaApp();
    bool HandleSeekRelease();
    bool HandleVisibleMessage(UINT& message, WPARAM& wParam);
    void PrepareMediaSurface();
    void DrawHubTile(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, bool& side, float& a, float& t, auto& brush,
        auto& ink, auto& label, const float& avail, const size_t& n);
    void PaintMediaScene(float& openProgress, bool& fluid, bool& arriving, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink,
        auto& words);
    std::optional<bool> DispatchTileActions(UINT& message, WPARAM& wParam, float& x, float& y, float& px, float& py);
    std::optional<bool> DispatchMediaPointer(UINT& message, float& x, float& y, float& px);
    std::optional<bool> DispatchMediaKeys(UINT& message, WPARAM& wParam);
};

}  // namespace otb
