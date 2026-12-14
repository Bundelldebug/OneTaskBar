#pragma once
#include <windows.h>
#include <wincodec.h>

#include <string>

#include "core/Com.h"

namespace otb {

// The desktop picture of the primary monitor as Windows shows it (C# DesktopWallpaper): the file from
// IDesktopWallpaper (per monitor, slideshow and Spotlight included), else the classic setting, else Windows' transcoded
// copy; laid out over the monitor by its position mode (fill, fit, stretch, centre, tile, span) on the background
// colour, at half the monitor's pixels (C# WidgetMaterial.Detail). Also its average colour (TileScheme.FromWallpaper).
struct Wallpaper {
    Com<IWICBitmapSource> picture;  // monitor-sized / 2, premultiplied BGRA; null when there is none
    int width = 0, height = 0;       // the monitor in pixels
    COLORREF average = RGB(0, 0, 0);
    bool valid = false;

    static Wallpaper Read(const RECT& monitor);

private:
    static void ScaleWallpaper(auto& position, UINT& cw, UINT& ch, auto& canvas, auto& wic, auto& frame);
    static void ComposeBackground(COLORREF& background, auto& canvas);
};

}  // namespace otb
