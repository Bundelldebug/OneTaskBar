#pragma once
#include <windows.h>

#include <string>
#include <vector>

#include "desktop/Wallpaper.h"
#include "desktop/WidgetTiles.h"

namespace otb {

// One monitor as the widgets see it (C# MonitorIdentity and DesktopWidgets.Work): saved places are DIPs from the
// corner of its work area, and each monitor has its own picture and tile colours.
struct WidgetScreen {
    std::wstring id;      // "id:" and the display's interface path, as C# saves it
    std::wstring device;  // the display name, which saves from before identities hold
    RECT bounds{}, work{};
    float scale = 1, width = 0, height = 0;  // the work area in DIPs
    bool enabled = true, glass = true;
    float opacity = 1;
    int blurRadius = 26;
    Wallpaper wallpaper;
    TileScheme scheme{};
};

// The connected monitors, the primary one first.
std::vector<WidgetScreen> ReadWidgetScreens();
// The monitor a saved "Monitor" value names (empty: the primary), or -1 when it is not connected now.
int FindWidgetScreen(const std::vector<WidgetScreen>& screens, const std::wstring& saved);
// The monitor at a screen point (the nearest one outside them all).
int WidgetScreenAt(const std::vector<WidgetScreen>& screens, POINT at);

}  // namespace otb
