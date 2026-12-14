#pragma once
#include <wincodec.h>

#include <optional>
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
// Same outline as the themed app bitmap, using a shared unit path rather than rebuilding it each frame.
void FillSquircle(ID2D1DeviceContext* context, const D2D1_RECT_F& box, ID2D1Brush* brush);
bool Check();  // isolated --icons-test

// The icon editor's rule: 0 automatic, 1 the original, 2 a tile of the original, 3 a tile of an own image, 4 the
// own image as it is; the tile's colour (the artwork's without one) and how much of the tile the picture takes.
struct Choice {
    int mode = 0;
    std::optional<D2D1_COLOR_F> colour;
    int percent = 72;
};
// AppIconTheme.Preview with a rule that is not saved yet; `result` is empty when there is nothing to draw.
void Draw(ID2D1DeviceContext* context, Com<ID2D1Bitmap>& result, IWICBitmapSource* original, int pixels, const std::wstring& identity,
          const Choice& choice, IWICBitmapSource* custom, bool squircle);
// An image file as a bitmap source (empty when it cannot be read).
Com<IWICBitmapSource> LoadImage(const std::wstring& path);
// `source` fitted into a square of `size`, and a drawn bitmap read back, for saving.
Com<IWICBitmap> Raster(IWICBitmapSource* source, int size);
Com<IWICBitmap> ReadBack(ID2D1Bitmap* bitmap, int size);
// The saved rules are read again.
void ReloadRules();

// Drops the offscreen drawing context (before COM shuts down).
void Release();

}  // namespace iconshape

}  // namespace otb
