#pragma once
#include "ui/Shapes.h"

namespace otb::headline {
inline void Rim(ID2D1DeviceContext* c, const D2D1_RECT_F& box, D2D1_COLOR_F colour, float alpha) {
    if (alpha <= 0 || box.right <= box.left || box.bottom <= box.top) return;
    auto shape = Squircle(box, (box.bottom - box.top) / 2, 2.65);
    Com<ID2D1SolidColorBrush> brush;
    if (!shape || FAILED(c->CreateSolidColorBrush(colour, brush.Put()))) return;
    for (int i = 4; i >= 1; --i) {
        brush->SetOpacity(alpha * (.04f + .025f * (4 - i)));
        c->DrawGeometry(shape.Get(), brush.Get(), i * 2.f);
    }
    brush->SetOpacity(alpha * .95f);
    c->DrawGeometry(shape.Get(), brush.Get(), 1.25f);
}
}
