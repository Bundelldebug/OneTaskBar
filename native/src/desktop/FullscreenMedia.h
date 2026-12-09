#pragma once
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
};

}  // namespace otb
