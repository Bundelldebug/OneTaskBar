#pragma once
#include <wincodec.h>

#include "gfx/Graphics.h"

namespace otb {

// C# ArtworkPalette: the cover's dominant colour (a 32 px sample, colourful bins preferred), the player tone made from
// it (darkened until white text on it reaches 5.4:1) and the progress colour (the dominant stretched to full range).
struct ArtworkPalette {
    D2D1_COLOR_F dominant, background, progress;
    static ArtworkPalette Read(IWICBitmapSource* cover);  // Neutral without a cover
    static ArtworkPalette Neutral();

private:
    static ArtworkPalette SelectPaletteColor(auto& pixels);
};

}  // namespace otb
