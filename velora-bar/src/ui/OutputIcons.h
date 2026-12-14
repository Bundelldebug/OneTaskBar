#pragma once
#include "gfx/Graphics.h"
#include <string>

namespace otb::output_icons {
// Called by Glyphs inside its 24-unit transform. Original silhouettes; no vendor bitmap is shipped.
bool Draw(ID2D1DeviceContext* context, const std::string& kind, D2D1_COLOR_F ink);
void Slash(ID2D1DeviceContext* context, D2D1_COLOR_F ink, D2D1_POINT_2F center, float size);
void Release();
size_t CachedPaths();
}
