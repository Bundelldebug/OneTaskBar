#pragma once
#include <windows.h>

namespace otb {

// C# LiquidReadability: light text on thin glass is hard to read over a white window, so the brightness of a thin strip
// of screen just outside each edge of a panel steps the tint darker (0 = the thinnest glass, up to 4).
namespace readability {

// The mean brightness (0..1) of the four strips around `box` (screen pixels); -1 when nothing could be read.
double Around(const RECT& box, float scale);
// Dark and mid backdrops need nothing; the tint deepens as the backdrop approaches white.
int Level(double brightness);
// The step for a panel at `box`; 0 outside the Fluid UI.
int For(const RECT& box, float scale);
// The same for a popup already placed.
int At(HWND window, float scale);

}  // namespace readability

}  // namespace otb
