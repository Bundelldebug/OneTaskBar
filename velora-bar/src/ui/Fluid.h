#pragma once
#include <d2d1_1.h>

namespace otb {

class Json;

// The Fluid UI's light (C# Fluid, FluidAutoGlow): the glow colour the settings choose.
namespace fluid {

// Reads FluidGlow / FluidGlowColor (called by style::Reload while the Fluid UI is chosen).
void Reload(const Json& settings);
// The glow at `alpha` (0..255); fully clear while the glow is off.
D2D1_COLOR_F Glow(int alpha);
// The glow lightened toward white, for rims.
D2D1_COLOR_F Pale(int alpha);
// Whether a notification glows in its icon's own colour (the glow is on and FluidIconGlow).
bool IconGlows();
// A colour of the Fluid design (drawn for the orange glow) in the chosen one: its hue turned as far as the glow is from
// orange and its saturation scaled; grey while the glow is off.
D2D1_COLOR_F Tint(D2D1_COLOR_F colour);
// The wallpaper light itself, whatever glow is chosen.
D2D1_COLOR_F WallpaperLight();

}  // namespace fluid

}  // namespace otb
