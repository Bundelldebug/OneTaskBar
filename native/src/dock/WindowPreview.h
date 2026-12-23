#pragma once
#include <optional>
#include <windows.h>
#include <dwmapi.h>

#include <memory>
#include <string>
#include <vector>

#include "ui/FluidArrival.h"
#include "ui/OutsideClick.h"
#include "gfx/Surface.h"
#include "shell/SnapGroups.h"

namespace otb {

// The dock's window previews (C# WindowPreview / WindowPreviewManager): resting on an app with windows for 280 ms
// shows a glass popup 12 above its button with the app's name and a live DWM thumbnail of each window (client area,
// fitted into a 300-wide tile on #383D3A with radius 8) under the window's title and a close key; three to a page with
// ‹ › keys. A press on a tile brings that window forward; leaving the button and the popup closes it after 180 ms.
// Windows that go away leave the popup (checked every 700 ms while it shows).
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
    DWM_THUMBNAIL_PROPERTIES ThumbnailPlace(const SIZE& srcSize, const D2D1_RECT_F& destDip, float alpha) const;
    void PlaceThumbnail(HTHUMBNAIL thumb, SIZE& srcSize, RECT& lastImg, RECT& lastCrop, BYTE& lastOp, bool& pub, float alpha,
                        const D2D1_RECT_F& destDip);
    void PlaceTileThumbnails(Tile& tile);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitTile(float x, float y, bool& onClose) const;

    Surface surface;
    FluidArrival arrival;  // the Fluid UI's entrance
    std::wstring key, name, shownKey;
    std::vector<HWND> sources;
    std::vector<snap_groups::Group> snapGroups;
    std::vector<Tile> tiles, ghosts;
    std::wstring drawnName, priorName;
    RECT origin{}, targetBox{}, currentBox{};
    float fromWidth = 0, toWidth = 0, progress = 1, closeFade = 1, leaveFade = 1;
    double elapsed = 0, closeElapsed = 0, leaveElapsed = 0;
    HWND closing = nullptr;
    DWORD closingPid = 0;
    bool closingSent = false;
    int legibility = 0;
    char morphKey = 0, closeKey = 0, leaveKey = 0;
    RECT anchor{};
    int page = 0, pageSize = 3, hoverTile = -1, hoverKey = 0;  // hoverKey: 1 close of hoverTile, 2 back, 3 next
    bool hoverClose = false, tracking = false, overPopup = false;
    float tileWidth = 300, width = 0;
    D2D1_RECT_F back{}, next{};
    int pages = 1;

    void BuildPreviewPage();
    std::vector<float> DesiredWidths(const RECT& workArea) const;
    void FillGroupTile(Tile& tile, const snap_groups::Group& grp);
    void PlaceTiles(const std::vector<float>& desiredWidths, size_t startIdx, size_t endIdx, float shrink);
    void DrawPreviewTile(ID2D1DeviceContext*& context, auto& brush);
    bool TrackPreviewClose(float& x, float& y);
    bool SwitchPreviewPage(LRESULT& result, float& x, float& y);
    void MatchMorphBounds(auto& previous, bool& animate, const float& direction);
    void MatchGroupTile(Tile& t, auto& previous, float direction);
    std::optional<bool> HandlePreviewEvents(UINT& message, WPARAM& wParam, float& x, float& y);
};

}  // namespace otb
