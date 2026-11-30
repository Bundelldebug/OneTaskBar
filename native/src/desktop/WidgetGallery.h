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
// the monitor (when there is more than one), a search box, and every widget size as a key with its live tile drawn 66
// high over its name, three to a row. A press adds that widget; the sheet stays open.
class WidgetGallery {
public:
    struct Choice {
        std::wstring family, span, title;
    };
    WidgetGallery(std::vector<Choice> choices);
    // `anchor`: where the desktop menu was opened (screen pixels); new widgets start there, on that monitor.
    void Open(std::vector<WidgetScreen> screens, std::optional<POINT> anchor);
    void Hide();
    bool Visible() const { return surface.Visible(); }
    // The tiles' colours (the wallpaper tint of the primary monitor).
    TileScheme scheme{};
    // Adds the widget on monitor `screen` near `at` (screen pixels, when set); returns the line to show.
    std::function<std::wstring(const std::wstring& family, const std::wstring& span, int screen, std::optional<POINT> at)> add;

private:
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Render();
    void Tile(ID2D1DeviceContext* context, const Choice& choice, const D2D1_RECT_F& key);
    std::vector<int> Shown() const;

    Surface surface{L"One TaskBar · 바탕화면 위젯", false, true};
    TextField search;
    std::vector<Choice> choices;
    std::vector<WidgetScreen> screens;
    std::optional<POINT> anchor;
    std::wstring status;
    int screen = 0, hovered = -1;
    float scroll = 0;
    bool tracking = false;
};

}  // namespace otb
