#pragma once
#include <string>

#include "gfx/Graphics.h"
#include "ui/Glyphs.h"

namespace otb {

// DuoStatusGlyph (DuoStatusIcon): the battery as a ring broken by its percentage, the network inside it and the volume
// as up to four dots under it, in a 32 x 34 box.
struct DuoState {
    int level = -1;      // percent; -1 without a battery
    bool low = false;    // 20 % or less and not plugged in
    bool powered = false;
    std::string network;  // the Wi-Fi glyph; empty without Wi-Fi
    WifiMark mark;
    float networkAlpha = 1;
    int dots = 0;  // 0..4
    D2D1_COLOR_F ink{};
    bool darkDock = true;
};

// `phase` is the plug-in pulse (0..1, already eased); negative when there is none.
void DrawDuoStatus(ID2D1DeviceContext* context, D2D1_POINT_2F corner, const DuoState& state, float phase);

// The pulse `seconds` after the charger came (2.2 s, cubic ease out); negative once it is over.
float DuoPulse(double seconds);

}  // namespace otb
