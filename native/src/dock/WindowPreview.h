#pragma once
#include <optional>
#include <windows.h>
#include <dwmapi.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/FluidArrival.h"
#include "ui/OutsideClick.h"
#include "gfx/Surface.h"
#include "system/MediaSession.h"
#include "shell/SnapGroups.h"

namespace otb {

// The dock's window previews (C# WindowPreview / WindowPreviewManager): resting on an app with windows for 280 ms
// shows a glass popup 12 above its button with the app's name and a live DWM thumbnail of each window (client area)
// under the window's title and a close key. Every tile takes its own window's shape, wide, tall or small, so the
// picture has no margins; too many for the screen come in pages with ‹ › keys. A press on a tile brings that window
// forward; leaving the button and the popup closes it after 180 ms. Windows that go away leave the popup and a resized
// one gets its new shape (checked every 700 ms while it shows).
struct GlassMenuItem;
// How much of a window is seen: ids `first` + the hundredths (dock/DockInput.cpp).
GlassMenuItem SeeThroughMenu(HWND window, int first);
// Usual sizes for the window, `first` + 0 to 6; `first` + 9 is the entry itself.
GlassMenuItem SizeMenu(HWND window, int first);

class WindowPreviews {
public:
    WindowPreviews();
    ~WindowPreviews();
    // The pointer rests on an app's button (`button` in screen pixels); no windows closes any popup.
    void Enter(const std::wstring& key, const std::wstring& name, const std::vector<HWND>& windows, const RECT& button);
    void Leave();
    void Close();
    bool Visible() const { return surface.Visible(); }
    HWND Handle() const { return surface.Handle(); }
    // A tile pulled out of the popup: the dock shows where its window would go, puts it there, or lets it be.
    enum class Pull { Move, Drop, Cancel };
    std::function<void(HWND window, POINT at, Pull)> pull;
    // Custom ClickShowsPreview: shows at once for the app under the pointer (its own key, so hovering keeps it).
    void ShowNow(const std::wstring& appKey, const std::wstring& appName, const std::vector<HWND>& windows, const RECT& button) {
        if (Visible() && shownKey == appKey && leaveFade >= 1.f) return;
        key = appKey;
        name = appName;
        sources = windows;
        anchor = button;
        Open();
    }
    // --panel-probe: shows at once for these windows.
    void ProbeShow(const std::wstring& name, const std::vector<HWND>& windows, const RECT& button);

private:
    bool heldOpen = false;  // checks: the pointer of whoever uses the PC does not close them
    OutsideClick outside;  // a press elsewhere closes them
    struct GroupPane {
        HWND source = nullptr;
        HTHUMBNAIL thumbnail = nullptr;
        SIZE sourceSize{};
        D2D1_RECT_F norm{};
        BYTE lastOpacity = 0;
        RECT lastImage{}, lastCrop{};
        bool published = false;
    };
    struct Tile {
        HWND source = nullptr;
        HTHUMBNAIL thumbnail = nullptr;
        std::wstring title;
        D2D1_RECT_F box{}, image{}, close{}, from{}, to{};
        float alpha = 1, fromAlpha = 1;
        SIZE sourceSize{};
        BYTE lastOpacity = 0;
        RECT lastImage{}, lastCrop{};
        bool published = false;
        bool isGroup = false;
        snap_groups::Group group;
        std::vector<GroupPane> panes;
    };
    friend class Dock;
    friend struct FeatureChecks;
    void Open();
    void StartMorph(std::vector<Tile> previous, RECT target, float targetWidth);
    void PaintMorph(float t);
    void CancelMotion();
    void BeginClose(HWND source);
    void SendClose();
    void Disappear();
    float TileAlpha(const Tile& tile) const;
    static void Unregister(Tile& tile);
    void PaintGlass();
    void Bind(Tile& tile);
    void Rebuild();
    void Release();
    void Render();
    void UpdateThumbnails();
    DWM_THUMBNAIL_PROPERTIES ThumbnailPlace(const SIZE& srcSize, const D2D1_RECT_F& destDip, float alpha, bool clientOnly) const;
    void PlaceThumbnail(HTHUMBNAIL thumb, SIZE& srcSize, RECT& lastImg, RECT& lastCrop, BYTE& lastOp, bool& pub, float alpha,
                        const D2D1_RECT_F& destDip, bool clientOnly);
    void PlaceTileThumbnails(Tile& tile);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitTile(float x, float y, bool& onClose) const;
    // What can be done with one window (the right button on its tile).
    void TileMenu(HWND source);
    // Room before the title for the mark of the window in use, or of a minimized one.
    static float TitleInset(const Tile& tile);
    // A rest over a cut title shows it whole.
    void RestOverTile(bool hot);

    Surface surface;
    FluidArrival arrival;  // the Fluid UI's entrance
    std::wstring key, name, shownKey;
    std::vector<HWND> sources;
    std::vector<snap_groups::Group> snapGroups;
    std::vector<Tile> tiles, ghosts;
    RECT origin{}, targetBox{}, currentBox{};
    float fromWidth = 0, toWidth = 0, progress = 1, closeFade = 1, leaveFade = 1;
    double elapsed = 0, closeElapsed = 0, leaveElapsed = 0;
    HWND closing = nullptr;
    DWORD closingPid = 0;
    bool closingSent = false;
    int legibility = 0;
    char morphKey = 0, closeKey = 0, leaveKey = 0;
    RECT anchor{};
    int page = 0, pageSize = 1, hoverTile = -1, hoverKey = 0;  // hoverKey: 1 close of hoverTile, 2 back, 3 next, 4 to 6 the player's
    // The player whose window this is: previous, play or pause, next under the pictures.
    std::unique_ptr<MediaSession> session;
    MediaSession::State media;
    bool player = false, probePlayer = false;  // checks: whatever plays belongs to these windows
    void ReadPlayer();
    void PlayerChanged();
    D2D1_RECT_F PlayerKey(int which) const;  // 0 to 2
    bool PlayerCan(int which) const;
    void DrawPlayerKeys(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const;
    void PressPlayerKey(int which);
    HWND pulled = nullptr;  // the tile's window under the press
    POINT pulledFrom{};
    bool pulling = false;
    void PullStart(float x, float y);
    bool PullMove();
    bool PullEnd(bool drop);
    bool hoverClose = false, tracking = false, overPopup = false;
    float width = 0;
    D2D1_RECT_F back{}, next{};
    int pages = 1;

    // The plate: the heading, the tiles (title row, picture, thin frame) and the foot. kHeight holds the tallest one.
    static constexpr UINT_PTR kRebuildTimer = 4;
    static constexpr float kSide = 16, kHead = 38, kFoot = 12, kTitle = 30, kFrame = 4, kGap = 8, kRadius = 8, kPlayer = 36, kHeight = 314 + kPlayer;
    D2D1_RECT_F plate{}, fromPlate{}, toPlate{};
    std::wstring drawnName, priorName;
    void BuildPreviewPage();
    SIZE ClientPicture(HWND window) const;
    static D2D1_SIZE_F PictureSize(SIZE source, const RECT& work, float scale);
    static void ShrinkToFit(std::vector<D2D1_SIZE_F>& sizes, float available);
    bool ShapesChanged() const;
    D2D1_RECT_F PlateFor(float plateWidth, float tallest) const;
    void DrawHeading(ID2D1DeviceContext* context) const;
    void FillGroupTile(Tile& tile, const snap_groups::Group& grp);
    void PlaceTiles(const std::vector<D2D1_SIZE_F>& sizes, const std::vector<SIZE>& pictures, size_t first);
    static bool SameWindows(const Tile& a, const Tile& b);
    static bool TakePictures(Tile& tile, std::vector<Tile>& previous);
    void PairTiles(std::vector<Tile>& previous);
    void PairAround(std::vector<Tile>& previous, const std::vector<bool>& kept);
    void MatchTiles(std::vector<Tile> previous, bool animate);
    void DrawPageKeys(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush) const;
    void DrawPreviewTile(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const Tile& tile, bool hot) const;
    bool TrackPreviewClose(float& x, float& y);
    bool SwitchPreviewPage(LRESULT& result, float& x, float& y);
    std::optional<bool> HandlePreviewEvents(UINT& message, WPARAM& wParam, float& x, float& y);
};

}  // namespace otb
