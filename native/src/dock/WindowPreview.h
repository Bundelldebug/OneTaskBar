#pragma once
#include <windows.h>
#include <dwmapi.h>

#include <memory>
#include <string>
#include <vector>

#include "ui/FluidArrival.h"
#include "ui/OutsideClick.h"
#include "gfx/Surface.h"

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
        if (Visible() && shownKey == appKey) return;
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
    struct Tile {
        HWND source = nullptr;
        HTHUMBNAIL thumbnail = nullptr;
        std::wstring title;
        D2D1_RECT_F box{}, image{}, close{};
    };
    void Open();
    void Rebuild();
    void Release();
    void Render();
    void UpdateThumbnails();
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitTile(float x, float y, bool& onClose) const;

    Surface surface;
    FluidArrival arrival;  // the Fluid UI's entrance
    std::wstring key, name, shownKey;
    std::vector<HWND> sources;
    std::vector<Tile> tiles;
    RECT anchor{};
    int page = 0, pageSize = 3, hoverTile = -1, hoverKey = 0;  // hoverKey: 1 close of hoverTile, 2 back, 3 next
    bool hoverClose = false, tracking = false, overPopup = false;
    float tileWidth = 300, width = 0;
    D2D1_RECT_F back{}, next{};
    int pages = 1;
};

}  // namespace otb
