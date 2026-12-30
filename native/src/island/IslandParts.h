#pragma once
#include <d2d1_1.h>
#include <d2d1effects.h>

#include <algorithm>
#include <functional>

#include "gfx/Graphics.h"
#include "gfx/Colours.h"

namespace otb::island {

// DIPs. The host is as large as the biggest card; only the shapes take the pointer.
constexpr float kHostWidth = 380, kHostHeight = 200, kTopInset = 1, kHeight = 24;
// The opened cards are drawn on a design two thirds their size and shown this much larger.
constexpr float kCardDesign = 1.5f;
constexpr float kIdleWidth = 46, kCompactWidth = 108, kSatelliteGap = 6;
// Volume, brightness and charging: one pill, the keyboard bar's slider inside the island's black.
constexpr float kLevelWidth = 236, kLevelHeight = 42, kLevelInset = 4;
constexpr float kCardWidth = 360, kMediaCardHeight = 192, kActivityCardHeight = 124, kCardRadius = 38;
constexpr float kNoticeWidth = 360, kNoticeHeight = 156;
// The squircle island's cards, from the phone videos.
constexpr float kSquircleCardWidth = 400, kSquircleCardRadius = 22, kSquircleCardTop = 12;
constexpr float kSquircleActivityWidth = 357, kSquircleActivityHeight = 108;
constexpr float kSquirclePillWidth = 124, kSquirclePillHeight = 30;
constexpr float kSquircleMediaWidth = 180, kCameraWidth = 36;
// The safe area above maximized windows (the top bar's height).
constexpr float kBandHeight = 26;

inline bool Inside(const D2D1_RECT_F& box, float x, float y) { return x >= box.left && x < box.right && y >= box.top && y < box.bottom; }

// A black outline's edge, given more steps than the one pixel of anti-aliasing: a faint line of `ink` along it.
inline void SoftEdge(ID2D1DeviceContext* context, ID2D1Geometry* shape, float scale, D2D1_COLOR_F ink = D2D1::ColorF(colour::kBlack, .34f)) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(ink, brush.Put());
    if (brush && shape) context->DrawGeometry(shape, brush.Get(), 1.f / std::max(1.f, scale));
}

// Draws `body` inside `clip` at `opacity`, blurred by `blur` DIPs while that is more than a hair.
inline void Soft(ID2D1DeviceContext* context, float blur, float opacity, ID2D1Geometry* clip, const std::function<void()>& body) {
    auto layered = [&] {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
        body();
        context->PopLayer();
    };
    if (blur < .25f) {
        layered();
        return;
    }
    // Recorded in pixels without the surface's atlas offset, then the blurred picture is put at that offset.
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    D2D1_MATRIX_3X2_F recorded = before;
    recorded._31 = recorded._32 = 0;
    Com<ID2D1CommandList> list;
    Com<ID2D1Image> target;
    Com<ID2D1Effect> effect;
    static const CLSID kGaussianBlur = {0x1FEB6D69, 0x2FE6, 0x4AC9, {0x8C, 0x58, 0x1D, 0x7F, 0x93, 0xE7, 0xA6, 0xA5}};
    context->GetTarget(target.Put());
    if (!target || FAILED(context->CreateCommandList(list.Put())) || FAILED(context->CreateEffect(kGaussianBlur, effect.Put()))) {
        layered();
        return;
    }
    context->SetTarget(list.Get());
    context->SetTransform(recorded);
    layered();
    context->SetTarget(target.Get());
    list->Close();
    float deviation = blur * before._11;
    effect->SetValue(0, D2D1_PROPERTY_TYPE_FLOAT, reinterpret_cast<const BYTE*>(&deviation), sizeof(deviation));
    effect->SetInput(0, list.Get());
    context->SetTransform(D2D1::Matrix3x2F::Translation(before._31, before._32));
    context->DrawImage(effect.Get(), D2D1_INTERPOLATION_MODE_LINEAR);
    context->SetTransform(before);
}

}  // namespace otb::island
