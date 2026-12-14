#pragma once
#include "system/TrayIcons.h"
#include "core/Com.h"
#include <d2d1_1.h>

namespace otb::tray_art {
bool Neutral(const TrayIconImage& image);
// Preserve colored status artwork; monochrome glyphs follow the host's contrast color.
Com<ID2D1Bitmap> Bitmap(ID2D1DeviceContext* context, const TrayIconImage& image, D2D1_COLOR_F ink);
}
