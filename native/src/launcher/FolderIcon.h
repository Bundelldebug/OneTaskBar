#pragma once
#include "gfx/Graphics.h"
#include "shell/StartData.h"

namespace otb {
void DrawFolderIcon(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& icon, float pixelScale, HWND notify = nullptr, float opacity = 1);
}
