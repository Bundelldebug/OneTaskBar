#include "ui/PillLook.h"
#include "gfx/GradientStops.h"

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "gfx/Graphics.h"

namespace otb::pill_look {
namespace {
int state = -1;

// The outline as one figure from the top middle, clockwise, so a part of it can be drawn from there.
Com<ID2D1PathGeometry> Outline(const D2D1_RECT_F& box, float radius) {
    auto* factory = Graphics::Instance().D2DFactory();
    Com<ID2D1PathGeometry> path;
    if (!factory || FAILED(factory->CreatePathGeometry(path.Put()))) return {};
    Com<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.Put()))) return {};
    const float r = std::min({radius, (box.right - box.left) / 2, (box.bottom - box.top) / 2});
    const float middle = (box.left + box.right) / 2;
    auto arc = [&](float x, float y) {
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(x, y), D2D1::SizeF(r, r), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    };
    sink->BeginFigure(D2D1::Point2F(middle, box.top), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(box.right - r, box.top));
    arc(box.right, box.top + r);
    sink->AddLine(D2D1::Point2F(box.right, box.bottom - r));
    arc(box.right - r, box.bottom);
    sink->AddLine(D2D1::Point2F(box.left + r, box.bottom));
    arc(box.left, box.bottom - r);
    sink->AddLine(D2D1::Point2F(box.left, box.top + r));
    arc(box.left + r, box.top);
    sink->AddLine(D2D1::Point2F(middle, box.top));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    return path;
}

D2D1_RECT_F Grow(const D2D1_RECT_F& box, float by) { return D2D1::RectF(box.left - by, box.top - by, box.right + by, box.bottom + by); }
}  // namespace

bool On() {
    if (state < 0) Reload();
    return state == 1;
}

void Reload() { state = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["LivePill"].Bool(false) ? 1 : 0; }

void Halo(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour, float strength) {
    if (strength <= 0 || box.right - box.left < 2) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (!brush) return;
    // The glow: a few widening strokes outside the edge, each fainter.
    for (int i = 4; i >= 1; --i) {
        const float out = i * 1.5f;
        brush->SetColor(D2D1::ColorF(colour.r, colour.g, colour.b, colour.a * strength * .085f * (5 - i)));
        context->DrawRoundedRectangle(D2D1::RoundedRect(Grow(box, out - .5f), radius + out, radius + out), brush.Get(), 1.8f);
    }
    // The rim: the colour, lit from above.
    Com<ID2D1GradientStopCollection> stops;
    const D2D1_GRADIENT_STOP gradient[] = {
        {0.f, D2D1::ColorF(std::min(1.f, colour.r * .55f + .45f), std::min(1.f, colour.g * .55f + .45f), std::min(1.f, colour.b * .55f + .45f),
                           std::min(1.f, .95f * strength))},
        {.55f, D2D1::ColorF(colour.r, colour.g, colour.b, .7f * strength)},
        {1.f, D2D1::ColorF(colour.r, colour.g, colour.b, .35f * strength)},
    };
    stops = gradient::Stops(context, gradient, 3);
    Com<ID2D1LinearGradientBrush> rim;
    if (stops)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.bottom)), stops.Get(),
                                           rim.Put());
    if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(Grow(box, -.6f), radius - .6f, radius - .6f), rim.Get(), 1.2f);
}

void EdgeProgress(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double progress, D2D1_COLOR_F colour, float width) {
    if (!std::isfinite(progress)) return;
    progress = std::clamp(progress, 0.0, 1.0);
    const D2D1_RECT_F edge = Grow(box, -width / 2);
    auto path = Outline(edge, std::max(0.f, radius - width / 2));
    if (!path) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour.r, colour.g, colour.b, colour.a * .18f), brush.Put());
    if (!brush) return;
    context->DrawGeometry(path.Get(), brush.Get(), width);
    if (progress <= 0) return;
    brush->SetColor(colour);
    if (progress >= .999) {
        context->DrawGeometry(path.Get(), brush.Get(), width);
        return;
    }
    float length = 0;
    path->ComputeLength(nullptr, &length);
    if (length <= 0) return;
    // A dash as long as the part passed, then a gap longer than the rest (dashes count in stroke widths).
    const float dashes[] = {float(length * progress) / width, length / width + 1};
    Com<ID2D1StrokeStyle> stroke;
    Graphics::Instance().D2DFactory()->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_CUSTOM, 0),
        dashes, 2, stroke.Put());
    context->DrawGeometry(path.Get(), brush.Get(), width, stroke.Get());
}

void Countdown(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, double left, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour.r, colour.g, colour.b, .22f), brush.Put());
    if (!brush) return;
    context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get(), 2.2f);
    left = std::clamp(std::isfinite(left) ? left : 0.0, 0.0, 1.0);
    if (left <= 0) return;
    brush->SetColor(colour);
    if (left >= .999) {
        context->DrawEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get(), 2.2f);
        return;
    }
    // From the top, clockwise, as much as is left.
    const double end = -1.5707963 + left * 6.2831853;
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return;
    sink->BeginFigure(D2D1::Point2F(centre.x, centre.y - radius), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(centre.x + radius * float(std::cos(end)), centre.y + radius * float(std::sin(end))), D2D1::SizeF(radius, radius),
                                  0, D2D1_SWEEP_DIRECTION_CLOCKWISE, left > .5 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    Com<ID2D1StrokeStyle> round;
    Graphics::Instance().D2DFactory()->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, round.Put());
    context->DrawGeometry(path.Get(), brush.Get(), 2.2f, round.Get());
}

}  // namespace otb::pill_look
