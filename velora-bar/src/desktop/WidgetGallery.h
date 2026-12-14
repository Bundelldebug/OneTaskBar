#pragma once
#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "desktop/WidgetScreens.h"
#include "desktop/WidgetTiles.h"
#include "gfx/Surface.h"
#include "ui/TextField.h"

namespace otb {

// The C# DesktopWidgetGallery sheet: 540 x 680 panel glass in the middle of the screen with "바탕화면 위젯" and "완료",
// the monitor (when there is more than one), a search box, the categories, and every widget size as a key with its live
// tile (in its own colour under Fluid) drawn 66 high over its name, three to a row, under its category's heading. A
// press adds that widget; the sheet stays open.
class WidgetGallery {
public:
    struct Choice {
        std::wstring family, span, title;
        int category = 0;
    };
    WidgetGallery(std::vector<Choice> choices);
    // `anchor`: where the desktop menu was opened (screen pixels); new widgets start there, on that monitor.
    void Open(std::vector<WidgetScreen> screens, std::optional<POINT> anchor);
    void Hide();
    bool Visible() const { return surface.Visible(); }
    // The tiles' colours (the wallpaper tint of the primary monitor).
    TileScheme scheme{};
    // The tiles in their own colours (Fluid), and the squircle icon option for the favourite apps.
    bool coloured = false, squircle = false;
    // Adds the widget on monitor `screen` near `at` (screen pixels, when set); returns the line to show.
    std::function<std::wstring(const std::wstring& family, const std::wstring& span, int screen, std::optional<POINT> at)> add;

private:
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Render();
    void Tile(ID2D1DeviceContext* context, int index, const D2D1_RECT_F& key);
    std::vector<int> Shown() const;
    // The list's content, top down: a heading (choice -1) or a widget key, at its place without scrolling.
    struct Item {
        D2D1_RECT_F box;
        int choice, category;
    };
    std::vector<Item> Layout(const D2D1_RECT_F& list) const;
    std::vector<std::pair<D2D1_RECT_F, int>> Chips() const;  // box and category (-1: all)
    std::vector<WidgetTile> tiles;                          // one per choice, kept while the sheet is open
    int category = -1;

    Surface surface{L"One TaskBar · 바탕화면 위젯", false, true};
    TextField search;
    std::vector<Choice> choices;
    std::vector<WidgetScreen> screens;
    std::optional<POINT> anchor;
    std::wstring status;
    int screen = 0, hovered = -1;
    float scroll = 0;
    bool tracking = false;

    void DrawGalleryCard(bool& monitors, ID2D1DeviceContext*& context);
    bool FindGalleryItem(float& x, float& y, bool& monitors, auto& at);
    bool TrackGallerySelection(float& x, float& y, auto& at);
    bool HandleGalleryPointer(UINT& message, WPARAM& wParam, float& x, float& y, bool& monitors, auto& at);
};

}  // namespace otb
