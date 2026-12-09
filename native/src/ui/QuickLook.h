#pragma once

#include <algorithm>
#include "ui/Material.h"

namespace otb::quick_look {

inline constexpr float kPanelRadius = 30.f;
inline constexpr float kClockSize = 28.f;
inline constexpr float kDateSize = 12.f;

inline float PanelCorner(float width, float height) {
    return std::min(kPanelRadius, std::min(width, height) * .5f);
}

// The same filled control and lens edge appear in the Quick grid and companion controls.
// Palette and glyph remain with the caller because the companion can use a separate dock theme.
inline void Medallion(ID2D1DeviceContext* context, const D2D1_RECT_F& box,
                       const D2D1_COLOR_F& tone, bool edge = true) {
    const float rx=(box.right-box.left)*.5f, ry=(box.bottom-box.top)*.5f;
    if (rx<=0 || ry<=0) return;
    Com<ID2D1SolidColorBrush> brush;
    if (SUCCEEDED(context->CreateSolidColorBrush(tone,brush.Put())))
        context->FillEllipse(D2D1::Ellipse({box.left+rx,box.top+ry},rx,ry),brush.Get());
    if (edge) material::GlassEdge(context,box,std::min(rx,ry));
}

}  // namespace otb::quick_look
