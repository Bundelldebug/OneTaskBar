#pragma once
#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"
#include "gfx/Colours.h"
#include "ui/Glyphs.h"
#include "ui/LiveActivityView.h"
#include "ui/Shapes.h"

// The Samsung Headline look: a black capsule with a lit rim, and a tile inside whose edge runs parallel to that rim.
namespace otb::headline {
inline constexpr double kCurve = 2.65;
// The capsule's title: its size, and the room on either side of it.
inline constexpr float kTextSize = 14, kTextGap = 12;
// Where the cover's tile ends in a capsule this high and wide.
inline float TileRight(float high, float wide) { return std::min(high * 1.43f, wide * .44f); }

inline void Rim(ID2D1DeviceContext* c, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour, float alpha) {
    if (alpha <= 0 || box.right <= box.left || box.bottom <= box.top) return;
    auto shape = Squircle(box, radius, kCurve);
    Com<ID2D1SolidColorBrush> brush;
    if (!shape || FAILED(c->CreateSolidColorBrush(colour, brush.Put()))) return;
    for (int i = 4; i >= 1; --i) {
        brush->SetOpacity(alpha * (.04f + .025f * (4 - i)));
        c->DrawGeometry(shape.Get(), brush.Get(), i * 2.f);
    }
    brush->SetOpacity(alpha * .95f);
    c->DrawGeometry(shape.Get(), brush.Get(), 1.25f);
}

// `box` lies `inset` inside an outline of that radius: its corners are the outline's own, moved inwards, so the gap
// between them is the same all the way round.
inline Com<ID2D1PathGeometry> Inner(const D2D1_RECT_F& box, float inset, float radius) {
    constexpr int kSteps = 32;
    const float half = std::min(box.right - box.left, box.bottom - box.top) / 2;
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (half <= 0) return path;
    const float outer = std::min(radius, half + inset), own = outer - inset;
    if (own <= 0) return Squircle(box, 0, kCurve);
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put())))
        return Com<ID2D1PathGeometry>();
    D2D1_POINT_2F curve[kSteps + 1];
    for (int i = 0; i <= kSteps; ++i) {
        const double angle = i * 3.14159265358979 / 2 / kSteps, power = 2 / kCurve;
        const double x = i == kSteps ? 0 : std::pow(std::cos(angle), power), y = i == 0 ? 0 : std::pow(std::sin(angle), power);
        const double nx = std::pow(x, kCurve - 1), ny = std::pow(y, kCurve - 1), length = std::hypot(nx, ny);
        curve[i] = D2D1::Point2F(float(outer * x - inset * nx / length), float(outer * y - inset * ny / length));
    }
    const int across[] = {1, 1, -1, -1}, down[] = {-1, 1, 1, -1};
    for (int corner = 0; corner < 4; ++corner) {
        const float cx = across[corner] > 0 ? box.right - own : box.left + own, cy = down[corner] > 0 ? box.bottom - own : box.top + own;
        for (int step = 0; step <= kSteps; ++step) {
            const auto& at = curve[corner % 2 ? step : kSteps - step];
            const auto point = D2D1::Point2F(cx + across[corner] * at.x, cy + down[corner] * at.y);
            if (corner == 0 && step == 0) sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
            else sink->AddLine(point);
        }
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return path;
}

// An activity's icon filling the tile. A picture is drawn a little larger, so the tile's outline cuts it and not its own.
inline void Icon(ID2D1DeviceContext* c, const activity::Item& item, const D2D1_RECT_F& box, float inset, float radius, D2D1_COLOR_F colour) {
    auto shape = Inner(box, inset, radius);
    Com<ID2D1SolidColorBrush> brush;
    if (!shape || FAILED(c->CreateSolidColorBrush(colour, brush.Put()))) return;
    c->FillGeometry(shape.Get(), brush.Get());
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) {
        glyphs::Draw(c, activity::Glyph(item.kind), D2D1::ColorF(colour::kWhite), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2),
                     (box.bottom - box.top) * .62f);
        return;
    }
    const bool picture = item.kind != activity::Kind::Buds && (item.notice || !item.icon.empty());
    const float more = picture ? (box.bottom - box.top) * (item.notice ? .05f : .11f) : 0;
    c->PushLayer(D2D1::LayerParameters1(box, shape.Get()), nullptr);
    live_view::Icon(c, item, D2D1::RectF(box.left - more, box.top - more, box.right + more, box.bottom + more));
    c->PopLayer();
}
}  // namespace otb::headline
