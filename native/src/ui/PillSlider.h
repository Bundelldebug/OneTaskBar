#pragma once
#include "gfx/Graphics.h"

namespace otb {

// PillSlider.DrawGlass (UI 9.5): the card film capsule, a white fill from the left to `value` (0..100), the soft glass
// optics (a shade at the bottom and the .65 rim) and, when `glyph` is set, its icon at the left end (44 % of the
// height) in Text over the track and #35413B over the fill. Used by the quick settings sliders and the output page.
void DrawGlassSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph);

}  // namespace otb
