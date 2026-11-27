#pragma once
#include <wincodec.h>

#include <string>

#include "gfx/Graphics.h"

namespace otb {

// The C# squircle icon theme (AppIconTheme.Preview + AppIconShape with the "squircle icons" option on and no per-app
// override): an icon that is already a squircle stays as it is; square artwork becomes the tile, reaching past the
// outline; anything else sits on a squircle of its edge colour, or of white (black for a mark that is nearly all
// white), at 72-100 % of the tile, with the Samsung-style bevel along the rim. The squircle is the C# SquircleGeometry
// (superellipse n = 2.8) and fills the whole icon box, as the WPF DrawingImage does.
namespace iconshape {

// `identity` is the C# AppIconTheme.Identity (AppID, else target, else executable): it finds the icon editor's rule and
// feeds the CompactArtwork and Spotify rules. `squircle` is the "squircle icons" option; custom images apply without it.
Com<ID2D1Bitmap> Theme(ID2D1DeviceContext* context, IWICBitmapSource* original, int pixels, const std::wstring& identity, bool squircle);

// The squircle outline in a box (the C# SquircleGeometry.Create).
Com<ID2D1PathGeometry> Squircle(const D2D1_RECT_F& box);

// Drops the offscreen drawing context (before COM shuts down).
void Release();

}  // namespace iconshape

}  // namespace otb
