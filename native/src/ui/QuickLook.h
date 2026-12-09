#pragma once

#include <algorithm>
#include "ui/Material.h"

namespace otb::quick_look {

inline constexpr float kPanelRadius = 30.f;
inline constexpr float kClockSize = 28.f;
inline constexpr float kDateSize = 12.f;

struct TileMetrics { float size,cx,cy; };
inline TileMetrics Tile(const D2D1_RECT_F& r,bool solo,bool tall){
    const float w=r.right-r.left,h=r.bottom-r.top;
    const float size=solo?std::max(28.f,std::min(w,h)-2):std::min(42.f,std::max(28.f,std::min(w-12,h-10)));
    return {size,solo?(r.left+r.right)/2:r.left+(tall?5:7)+size/2,tall?r.top+7+size/2:(r.top+r.bottom)/2};
}
// Explicit vertical rhythm keeps the first line below the outer glass and shadow at any DPI.
inline float HeaderStart(float top,float height,float timeHeight,float dateHeight){
    return top+(height-timeHeight-dateHeight)*.5f;
}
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
