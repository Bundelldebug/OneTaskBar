#pragma once
#include <string>

#include "gfx/Graphics.h"

namespace otb {

// The C# app's line icons (Paint.Icon in src/Controls.cs), with the same paths, pen widths and round caps. Each is
// drawn in a 24-unit box; a C# Glyph of `size` DIPs draws it (size - 2) DIPs wide, centred.
struct WifiMark {
    int bars = 3;         // 0..3 lit waves (WifiLink.Bars); the others at 20 %
    int generation = 0;   // 4..7 draws the small generation number
    int traffic = -1;     // -1 no arrows, else bit 1 = sent, bit 2 = received (lit; otherwise 38 %)
};

namespace glyphs {
// kind: "wifi", "wifi-disconnected", "wifi-off", "volume", "volume-low", "mute", "up", "apps", "dock-search",
// "show-desktop", "bolt", "search", "close", "user", "folder", "phone", "home", "power", "back", "chevron", "laptop", ...
// Unknown kinds draw nothing: false.
bool Draw(ID2D1DeviceContext* context, const std::string& kind, D2D1_COLOR_F color, D2D1_POINT_2F center, float size,
          const WifiMark* wifi = nullptr);
// A WPF path string (absolute M L Q C A Z), as Geometry.Parse; figures closed with Z are filled.
Com<ID2D1PathGeometry> Path(const char* text);
}  // namespace glyphs

}  // namespace otb
