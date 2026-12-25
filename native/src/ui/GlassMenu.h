#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace otb {

// The C# context menus in the UI 9.5 look (MenuTheme with Glass95): a glass card of radius 24 with a 6 padding, rows
// of at least 40 (an 18 icon in a 28 column, the words at 13, the Glass95 text colour), a #22000000 rounded row under
// the pointer, disabled rows at 40 %, separators as 1 DIP lines. Run works like TrackPopupMenu(TPM_RETURNCMD): it
// shows the menu at a screen point (pixels; opening below and to the right of it, or above when there is no room), runs
// its own message loop and returns the chosen id, or 0 when the menu was dismissed (a press elsewhere, which the menu
// takes as Windows menus do, or Escape). Panels that are open stay open while it shows.
struct GlassMenuItem {
    int id = 0;  // 0 with an empty text: a separator
    std::wstring text;
    const char* glyph = nullptr;  // ui/Glyphs kind
    bool enabled = true;
    // A submenu (WPF MenuItem.Items): it opens beside the row on hover (after the system menu delay) or on a press.
    std::vector<GlassMenuItem> children;
};

namespace glass_menu {
int Run(const std::vector<GlassMenuItem>& items, POINT at);
// The keys on a menu of its own; `shown` may take a picture of it.
bool CheckKeys(const std::function<void(HWND)>& shown);
// True while a menu shows and `point` (screen pixels) is on it (LauncherPanel's outside test).
bool Contains(POINT point);
// Dismisses a showing menu (Run returns 0); for --panel-probe, which cannot press keys.
void Cancel();
}  // namespace glass_menu

}  // namespace otb
