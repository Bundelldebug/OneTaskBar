#pragma once
#include <windows.h>
#include <wincodec.h>

#include "gfx/Graphics.h"

namespace otb {

// C# RefractionGlass (LiquidRefraction): the pixels behind a surface are read once and drawn with the Prism glass
// profile: a quarter-circle bevel plus an outer lip bend the backdrop along the edge normal, then vibrance, tint, a
// dark inner line and a light-facing rim. It is a still of what was behind the surface when it appeared.
namespace refraction {

// The option is on and the liquid or Fluid glass is in use.
bool Enabled();
// The glass for `surface` (screen pixels), premultiplied, the size of `surface`. `rim`: only the edge band, fading
// inwards, to lie over a live blur. Read the screen before the surface is shown. Empty on failure.
Com<IWICBitmap> Still(const RECT& surface, float radius, float scale, bool dark, bool rim);
// Draws a still over `box` (DIPs).
void Draw(ID2D1DeviceContext* context, IWICBitmap* still, const D2D1_RECT_F& box);

}  // namespace refraction

}  // namespace otb
