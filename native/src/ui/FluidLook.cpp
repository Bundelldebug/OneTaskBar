#include "ui/FluidLook.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "ui/Fluid.h"

namespace otb {

namespace {

constexpr float kPi = 3.14159265f;

// The design's colours, turned to the chosen glow.
D2D1_COLOR_F Argb(int a, int r, int g, int b) {
    return fluid::Tint(D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f));
}

float Smooth(double a, double b, double x) {
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return float(t * t * (3 - 2 * t));
}

Com<ID2D1LinearGradientBrush> Linear(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count,
                                     D2D1_POINT_2F from, D2D1_POINT_2F to, float opacity = 1) {
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(context->CreateGradientStopCollection(stops, count, collection.Put()))) {
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), D2D1::BrushProperties(opacity),
                                           collection.Get(), brush.Put());
    }
    return brush;
}

Com<ID2D1RadialGradientBrush> Radial(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count,
                                     D2D1_POINT_2F centre, float rx, float ry, float opacity = 1) {
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (SUCCEEDED(context->CreateGradientStopCollection(stops, count, collection.Put()))) {
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(), rx, ry),
                                           D2D1::BrushProperties(opacity), collection.Get(), brush.Put());
    }
    return brush;
}

// Red Dot Fluid AI signature tri-tone gradient: Pure White -> Warm Peach/Amber -> Soft Lavender/Periwinkle.
Com<ID2D1LinearGradientBrush> TriToneLight(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float reach, float turn,
                                           float opacity) {
    D2D1_GRADIENT_STOP stops[] = {
        {0.00f, D2D1::ColorF(1.f, 1.f, 1.f, 1.f)},
        {0.26f, Argb(255, 255, 209, 140)},
        {0.58f, Argb(255, 238, 186, 224)},
        {0.84f, Argb(255, 180, 158, 250)},
        {1.00f, D2D1::ColorF(1.f, 1.f, 1.f, .96f)},
    };
    float x = std::cos(turn * 2 * kPi) * reach;
    float y = std::sin(turn * 2 * kPi) * reach;
    return Linear(context, stops, 5, D2D1::Point2F(centre.x - x, centre.y - y), D2D1::Point2F(centre.x + x, centre.y + y), opacity);
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    }
}

float Round(const D2D1_RECT_F& box, float radius) {
    return std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
}

}  // namespace

// Committed Fluid capsules: crisp pure white in Day mode, deep smoked luminous glass in Dark mode.
D2D1_COLOR_F fluid_look::Card(float alpha) {
    return style::Day() ? D2D1::ColorF(1.f, 1.f, 1.f, .94f * alpha)
                        : D2D1::ColorF(26 / 255.f, 30 / 255.f, 40 / 255.f, .62f * alpha);
}
D2D1_COLOR_F fluid_look::Pill(float alpha) {
    return style::Day() ? D2D1::ColorF(1.f, 1.f, 1.f, alpha)
                        : D2D1::ColorF(30 / 255.f, 34 / 255.f, 46 / 255.f, alpha);
}
D2D1_COLOR_F fluid_look::Ink(float alpha) {
    return style::Day() ? D2D1::ColorF(22 / 255.f, 24 / 255.f, 29 / 255.f, alpha)
                        : D2D1::ColorF(246 / 255.f, 248 / 255.f, 252 / 255.f, alpha);
}
D2D1_COLOR_F fluid_look::Faded(float alpha) {
    return style::Day() ? D2D1::ColorF(108 / 255.f, 113 / 255.f, 125 / 255.f, alpha)
                        : D2D1::ColorF(172 / 255.f, 180 / 255.f, 198 / 255.f, alpha);
}

Com<ID2D1LinearGradientBrush> fluid_look::FieldBrush(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, float alpha) {
    // Day: Red Dot warm diagonal mesh — tangerine coral (#F46A2E) -> apricot peach (#F6B290) -> sunlit ivory (#FAF6EE).
    D2D1_GRADIENT_STOP day[] = {
        {0.00f, Argb(255, 244, 106, 46)},
        {0.34f, Argb(255, 246, 152, 108)},
        {0.68f, Argb(255, 248, 212, 190)},
        {1.00f, Argb(255, 250, 246, 238)},
    };
    // Dark: Atmospheric twilight slate/OLED void with subtle deep teal and warm amber undertone.
    D2D1_GRADIENT_STOP night[] = {
        {0.00f, Argb(255, 14, 24, 34)},
        {0.36f, Argb(255, 16, 20, 28)},
        {0.72f, Argb(255, 32, 22, 26)},
        {1.00f, Argb(255, 58, 30, 22)},
    };
    if (style::Day()) {
        return Linear(context, day, 4, D2D1::Point2F(panel.left, panel.bottom), D2D1::Point2F(panel.right, panel.top), alpha);
    }
    return Linear(context, night, 4, D2D1::Point2F(panel.left, panel.top), D2D1::Point2F(panel.right, panel.bottom), alpha);
}

void fluid_look::Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, ID2D1Geometry* shape, float alpha) {
    if (alpha <= .01f || !shape) return;
    float w = std::max(1.f, panel.right - panel.left);
    float h = std::max(1.f, panel.bottom - panel.top);
    if (auto base = FieldBrush(context, panel, alpha)) {
        context->FillGeometry(shape, base.Get());
    }
    struct Pool {
        float x, y, across, down;
        int a, r, g, b;
    };
    // Organic diffused light pools inspired by the Red Dot Fluid AI gallery & video frames.
    static const Pool day[] = {
        {.84f, .10f, .88f, .62f, 185, 255, 251, 242},  // sunlit ivory crown
        {.08f, .46f, .78f, .64f, 155, 244, 106, 46},   // vibrant tangerine wave
        {.32f, .96f, .76f, .48f, 120, 246, 156, 110},  // warm apricot floor
        {.50f, .02f, .52f, .28f, 130, 255, 244, 214},  // top orb crown glow
    };
    static const Pool night[] = {
        {.90f, .16f, .78f, .54f, 145, 217, 107, 46},   // warm ember pool
        {.08f, .14f, .72f, .52f, 125, 54, 130, 162},   // atmospheric cerulean-teal pool
        {.22f, .92f, .68f, .46f, 92, 146, 114, 184},   // soft twilight lavender haze
        {.50f, .02f, .46f, .22f, 64, 255, 224, 192},   // subtle top crown lift
    };
    for (const Pool& pool : style::Day() ? day : night) {
        D2D1_GRADIENT_STOP stops[] = {
            {0.00f, Argb(pool.a, pool.r, pool.g, pool.b)},
            {0.52f, Argb(pool.a / 2, pool.r, pool.g, pool.b)},
            {1.00f, Argb(0, pool.r, pool.g, pool.b)},
        };
        D2D1_POINT_2F at = D2D1::Point2F(panel.left + w * pool.x, panel.top + h * pool.y);
        if (auto brush = Radial(context, stops, 3, at, w * pool.across, h * pool.down, alpha)) {
            context->FillGeometry(shape, brush.Get());
        }
    }
}

void fluid_look::Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, const D2D1_RECT_F& area, float radius, float alpha) {
    if (area.right - area.left <= 0 || area.bottom - area.top <= 0) return;
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1RoundedRectangleGeometry> shape;
    float r = Round(area, radius);
    if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(area, r, r), shape.Put()))) {
        Field(context, panel, shape.Get(), alpha);
    }
}

void fluid_look::CrownGlow(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, D2D1_POINT_2F notch, float opacity) {
    if (opacity <= .01f) return;
    float w = std::max(1.f, panel.right - panel.left);
    float h = std::max(1.f, panel.bottom - panel.top);
    float rx = std::min(w * .55f, 190.f);
    float ry = std::min(h * .36f, 110.f);
    D2D1_GRADIENT_STOP stops[] = {
        {0.00f, D2D1::ColorF(1.f, .98f, .92f, (style::Day() ? .72f : .34f) * opacity)},
        {0.42f, Argb(int((style::Day() ? 118 : 64) * opacity), 255, 214, 156)},
        {1.00f, Argb(0, 255, 214, 156)},
    };
    if (auto glow = Radial(context, stops, 3, notch, rx, ry, 1.f)) {
        context->FillEllipse(D2D1::Ellipse(notch, rx, ry), glow.Get());
    }
}

void fluid_look::SpatialPill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    float w = box.right - box.left;
    float h = box.bottom - box.top;
    if (opacity <= .01f || w < 3 || h < 3) return;
    float r = Round(box, radius);

    // Translucent spatial glass body with subtle warm/mist vertical gradient.
    D2D1_GRADIENT_STOP body[] = {
        {0.00f, style::Day() ? D2D1::ColorF(1.f, 1.f, 1.f, .44f * opacity) : D2D1::ColorF(1.f, 1.f, 1.f, .15f * opacity)},
        {0.55f, style::Day() ? D2D1::ColorF(1.f, .99f, .97f, .24f * opacity) : D2D1::ColorF(.09f, .11f, .15f, .36f * opacity)},
        {1.00f, style::Day() ? D2D1::ColorF(1.f, 1.f, 1.f, .38f * opacity) : D2D1::ColorF(1.f, 1.f, 1.f, .12f * opacity)},
    };
    if (auto fill = Linear(context, body, 3, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.left, box.bottom))) {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), fill.Get());
    }

    auto inset = [&](float by) {
        return D2D1::RectF(box.left + by, box.top + by, box.right - by, box.bottom - by);
    };

    // Soft inner frosted halo (gives the thick floating glass edge seen in the Red Dot AR & schedule frames).
    Com<ID2D1SolidColorBrush> mist;
    context->CreateSolidColorBrush(D2D1::ColorF(1.f, 1.f, 1.f, (style::Day() ? .24f : .11f) * opacity), mist.Put());
    if (mist) {
        context->DrawRoundedRectangle(D2D1::RoundedRect(inset(2.2f), std::max(0.f, r - 2.2f), std::max(0.f, r - 2.2f)), mist.Get(), 2.8f);
    }

    // Crisp directional 1.15 DIP luminous glass rim.
    D2D1_GRADIENT_STOP edge[] = {
        {0.00f, D2D1::ColorF(1.f, 1.f, 1.f, (style::Day() ? .88f : .54f) * opacity)},
        {0.48f, D2D1::ColorF(1.f, 1.f, 1.f, (style::Day() ? .38f : .18f) * opacity)},
        {1.00f, D2D1::ColorF(1.f, 1.f, 1.f, (style::Day() ? .70f : .34f) * opacity)},
    };
    if (auto rim = Linear(context, edge, 3, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom))) {
        context->DrawRoundedRectangle(D2D1::RoundedRect(inset(.6f), std::max(0.f, r - .6f), std::max(0.f, r - .6f)), rim.Get(), 1.15f);
    }
}

void fluid_look::Thread(ID2D1DeviceContext* context, const D2D1_RECT_F& from, const D2D1_RECT_F& to, bool across, float thickness, float opacity) {
    if (thickness < .6f || opacity <= .01f) return;
    float t = thickness / 2;
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
    auto point = [across](float along, float side) { return across ? D2D1::Point2F(along, side) : D2D1::Point2F(side, along); };
    float a0 = across ? from.left : from.top;
    float a1 = across ? from.right : from.bottom;
    float b0 = across ? to.left : to.top;
    float b1 = across ? to.right : to.bottom;
    bool forward = b0 + b1 >= a0 + a1;
    float start = forward ? a1 : a0;
    float end = forward ? b0 : b1;
    float into = forward ? 5.f : -5.f;
    float sideFrom = across ? (from.top + from.bottom) / 2 : (from.left + from.right) / 2;
    float sideTo = across ? (to.top + to.bottom) / 2 : (to.left + to.right) / 2;
    float low = across ? from.top : from.left;
    float high = across ? from.bottom : from.right;
    sideFrom = std::clamp(sideTo, std::min(low + t, sideFrom), std::max(high - t, sideFrom));
    float centre = (sideFrom + sideTo) / 2;
    float flare = t * 1.7f;
    float waist = t * .28f;
    sink->BeginFigure(point(start - into, sideFrom - flare), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddBezier(D2D1::BezierSegment(point(start, centre - waist), point(end, centre - waist), point(end + into, sideTo - flare)));
    sink->AddLine(point(end + into, sideTo + flare));
    sink->AddBezier(D2D1::BezierSegment(point(end, centre + waist), point(start, centre + waist), point(start - into, sideFrom + flare)));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, (style::Day() ? .86f : .44f) * opacity), brush.Put());
    if (brush) {
        context->FillGeometry(path.Get(), brush.Get());
    }
}

void fluid_look::Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float thickness, float turn, float opacity) {
    float w = box.right - box.left;
    float h = box.bottom - box.top;
    if (opacity <= .01f || w <= thickness || h <= thickness) return;
    D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    float reach = std::max(w, h) * .55f;
    float half = thickness / 2;
    float r = std::max(0.f, Round(box, radius) - half);
    auto rect = D2D1::RoundedRect(D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half), r, r);

    // Layered luminous bloom + medium glow + sharp tri-tone core (matching Red Dot "View Summary" luminous border).
    if (auto bloom = TriToneLight(context, centre, reach, turn, opacity * .20f)) {
        context->DrawRoundedRectangle(rect, bloom.Get(), thickness * 3.2f);
    }
    if (auto mid = TriToneLight(context, centre, reach, turn, opacity * .44f)) {
        context->DrawRoundedRectangle(rect, mid.Get(), thickness * 1.75f);
    }
    if (auto core = TriToneLight(context, centre, reach, turn, opacity)) {
        context->DrawRoundedRectangle(rect, core.Get(), thickness);
    }
}

void fluid_look::Orb(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, float turn, float opacity) {
    if (opacity <= .01f || radius < 2) return;
    float thickness = radius * .46f;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    // Gentle organic 3D perspective breathing rather than a flat coin spin.
    float squeeze = .82f + .18f * std::cos(turn * kPi * .8f);
    context->SetTransform(D2D1::Matrix3x2F::Scale(squeeze, 1.f, centre) * before);

    // Wide atmospheric bloom around the 3D luminous torus.
    D2D1_GRADIENT_STOP glow[] = {
        {0.00f, Argb(0, 255, 255, 255)},
        {0.44f, Argb(44, 255, 224, 186)},
        {0.68f, Argb(96, 255, 214, 172)},
        {0.85f, Argb(40, 182, 160, 250)},
        {1.00f, Argb(0, 182, 160, 250)},
    };
    float reach = radius * 1.85f;
    if (auto halo = Radial(context, glow, 5, centre, reach, reach, opacity)) {
        context->FillEllipse(D2D1::Ellipse(centre, reach, reach), halo.Get());
    }

    float ringR = radius - thickness / 2;
    // Soft outer luminous halo on the torus itself.
    if (auto outerGlow = TriToneLight(context, centre, radius * 1.15f, turn, opacity * .34f)) {
        context->DrawEllipse(D2D1::Ellipse(centre, ringR, ringR), outerGlow.Get(), thickness * 1.65f);
    }
    // Primary 3D luminous torus body.
    if (auto ring = TriToneLight(context, centre, radius, turn, opacity)) {
        context->DrawEllipse(D2D1::Ellipse(centre, ringR, ringR), ring.Get(), thickness);
    }
    // Crisp specular white-hot inner crest for 3D glossy volume.
    Com<ID2D1SolidColorBrush> crest;
    context->CreateSolidColorBrush(D2D1::ColorF(1.f, 1.f, 1.f, .52f * opacity), crest.Put());
    if (crest) {
        context->DrawEllipse(D2D1::Ellipse(centre, ringR, ringR), crest.Get(), std::max(.8f, thickness * .24f));
    }
    context->SetTransform(before);
}

void fluid_look::Hollow(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float radius) {
    if (area.right - area.left <= 0 || area.bottom - area.top <= 0) return;
    D2D1_PRIMITIVE_BLEND before = context->GetPrimitiveBlend();
    context->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
    Fill(context, area, Round(area, radius), D2D1::ColorF(0, 0, 0, 0));
    context->SetPrimitiveBlend(before);
}

void fluid_look::Morph(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float ring, const D2D1_RECT_F& box, float corner,
                       float grown, float time, float turn, bool hide, float opacity) {
    auto mix = [grown](float a, float b) { return a + (b - a) * grown; };
    D2D1_RECT_F shape = D2D1::RectF(mix(centre.x - ring, box.left), mix(centre.y - ring, box.top),
                                    mix(centre.x + ring, box.right), mix(centre.y + ring, box.bottom));
    float r = Round(shape, mix(ring, corner));
    if (hide) {
        Com<ID2D1Factory> factory;
        context->GetFactory(factory.Put());
        Com<ID2D1RectangleGeometry> outer;
        Com<ID2D1RoundedRectangleGeometry> inner;
        Com<ID2D1GeometryGroup> group;
        if (factory &&
            SUCCEEDED(factory->CreateRectangleGeometry(D2D1::RectF(box.left - 3, box.top - 3, box.right + 3, box.bottom + 3), outer.Put())) &&
            SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, r, r), inner.Put()))) {
            ID2D1Geometry* both[] = {outer.Get(), inner.Get()};
            if (SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE, both, 2, group.Put()))) {
                Com<ID2D1SolidColorBrush> nothing;
                context->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), nothing.Put());
                D2D1_PRIMITIVE_BLEND before = context->GetPrimitiveBlend();
                context->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
                if (nothing) context->FillGeometry(group.Get(), nothing.Get());
                context->SetPrimitiveBlend(before);
            }
        }
    }
    if (hide && time < .58f) {
        Hollow(context, shape, r);
    }
    float thickness = ring * .46f + (1.8f - ring * .46f) * std::min(1.f, grown);
    Rim(context, shape, r, thickness, turn, opacity);
}

namespace fluid_look {
static void BuildMembraneEdge(auto& sheet, auto& sink) {
    constexpr float k = .5523f;
    float l = sheet.box.left;
    float t = sheet.box.top;
    float w = std::max(1.f, sheet.box.right - l);
    float h = std::max(1.f, sheet.box.bottom - t);
    float r = l + w;
    float b = t + h;
    float rad = std::clamp(sheet.corner, 0.f, std::min(w, h) / 2);
    auto point = [](float x, float y) { return D2D1::Point2F(x, y); };
    auto curve = [&](D2D1_POINT_2F a, D2D1_POINT_2F c, D2D1_POINT_2F to) { sink->AddBezier(D2D1::BezierSegment(a, c, to)); };
    // Smooth organic metaball-style concave notch cradling the hovering AI orb.
    auto groove = [&](int edge, D2D1_POINT_2F u, D2D1_POINT_2F n) {
        if (sheet.edge != edge || sheet.depth <= .5f) return;
        bool flat = edge == 0 || edge == 3;
        float from = (flat ? l : t) + rad;
        float to = (flat ? r : b) - rad;
        float targetWide = std::max(sheet.wide, 76.f);
        float wide = std::min(targetWide, to - from);
        if (wide <= 28) return;
        float deep = std::min(sheet.depth * std::min(1.f, wide / targetWide), (flat ? h : w) * .45f);
        float middle = std::clamp(sheet.at, from + wide / 2, std::max(from + wide / 2, to - wide / 2));
        D2D1_POINT_2F c = flat ? point(middle, edge == 0 ? t : b) : point(edge == 1 ? l : r, middle);
        auto at = [&](float along, float in) { return point(c.x + u.x * along + n.x * in, c.y + u.y * along + n.y * in); };
        sink->AddLine(at(-wide / 2, 0));
        curve(at(-wide * .28f, 0), at(-wide * .22f, deep), at(0, deep));
        curve(at(wide * .22f, deep), at(wide * .28f, 0), at(wide / 2, 0));
    };
    sink->BeginFigure(point(l + rad, t), D2D1_FIGURE_BEGIN_FILLED);
    groove(0, point(1, 0), point(0, 1));
    sink->AddLine(point(r - rad, t));
    curve(point(r - rad + rad * k, t), point(r, t + rad - rad * k), point(r, t + rad));
    groove(2, point(0, 1), point(-1, 0));
    sink->AddLine(point(r, b - rad));
    curve(point(r, b - rad + rad * k), point(r - rad + rad * k, b), point(r - rad, b));
    groove(3, point(-1, 0), point(0, -1));
    sink->AddLine(point(l + rad, b));
    curve(point(l + rad - rad * k, b), point(l, b - rad + rad * k), point(l, b - rad));
    groove(1, point(0, -1), point(1, 0));
    sink->AddLine(point(l, t + rad));
    curve(point(l, t + rad - rad * k), point(l + rad - rad * k, t), point(l + rad, t));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
}
}  // namespace fluid_look

Com<ID2D1PathGeometry> fluid_look::Membrane(ID2D1DeviceContext* context, const Sheet& sheet) {
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return {};
    BuildMembraneEdge(sheet, sink);
    sink->Close();
    return path;
}

D2D1_RECT_F fluid_look::Typing(const D2D1_RECT_F& box, double seconds) {
    double t = std::clamp((seconds - .10) / .36, 0.0, 1.0);
    float k = 1 - float((1 - t) * (1 - t) * (1 - t));
    float narrow = std::min(28.f, box.right - box.left);
    return D2D1::RectF(box.left, box.top, box.left + narrow + (box.right - box.left - narrow) * k, box.bottom);
}

void fluid_look::Ghost(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    SpatialPill(context, box, radius, opacity);
}

void fluid_look::Wipe(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head) {
    float w = box.right - box.left;
    float r = Round(box, radius);
    if (head <= 0 || w < 3) return;
    constexpr float soft = .28f;
    float at = head * (1 + soft);
    D2D1_GRADIENT_STOP face[] = {{0.f, Pill(1)}, {0.72f, Pill(.92f)}, {1.f, Pill(0)}};
    float edge = box.left + w * at;
    if (auto brush = Linear(context, face, 3, D2D1::Point2F(edge - w * soft, 0), D2D1::Point2F(edge, 0))) {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
    }
    // Soft pearlescent bloom spilling across the glass-to-solid condensation wave front.
    float fade = 1 - Smooth(.72, 1, head);
    if (fade <= .01f) return;
    D2D1_POINT_2F centre = D2D1::Point2F(std::clamp(edge - w * soft * .55f, box.left, box.right), (box.top + box.bottom) / 2);
    D2D1_GRADIENT_STOP glow[] = {
        {0.00f, D2D1::ColorF(1.f, 1.f, 1.f, (style::Day() ? .90f : .42f) * fade)},
        {0.55f, Argb(int((style::Day() ? 110 : 54) * fade), 255, 224, 188)},
        {1.00f, D2D1::ColorF(1.f, 1.f, 1.f, 0.f)},
    };
    float reach = (box.bottom - box.top) * 1.05f;
    if (auto brush = Radial(context, glow, 3, centre, reach * .85f, reach)) {
        context->FillEllipse(D2D1::Ellipse(centre, reach * .85f, reach), brush.Get());
    }
}

void fluid_look::Sweep(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head) {
    float w = box.right - box.left;
    float h = box.bottom - box.top;
    if (head <= 0 || head >= 1 || w < 3 || h < 3) return;
    float r = Round(box, radius);
    float half = std::max(16.f, w * .22f);
    float at = box.left - half * .4f + (w + half * 1.4f) * head;
    float strength = Smooth(0, .14, head) * (1 - Smooth(.68, 1, head));
    D2D1_GRADIENT_STOP band[] = {
        {0.00f, D2D1::ColorF(1.f, 1.f, 1.f, 0.f)},
        {0.48f, Argb(int(128 * strength), 255, 224, 186)},
        {0.68f, D2D1::ColorF(1.f, 1.f, 1.f, .58f * strength)},
        {1.00f, D2D1::ColorF(1.f, 1.f, 1.f, 0.f)},
    };
    if (auto brush = Linear(context, band, 4, D2D1::Point2F(at - half, 0), D2D1::Point2F(at + half * .65f, 0))) {
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
    }
}

void fluid_look::Arrive(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double seconds,
                        const std::function<void()>& body) {
    if (seconds >= kArriveSeconds) {
        body();
        return;
    }
    if (seconds <= 0) return;
    float head = float(std::clamp((seconds - .16) / (kArriveSeconds - .16), 0.0, 1.0));
    if (head < 1) {
        Ghost(context, box, radius, Smooth(0, .09, seconds) * (1 - Smooth(.52, 1, head)));
    }
    if (head <= 0) return;
    Wipe(context, box, radius, head);
    float shown = Smooth(.32, 1, head);
    if (shown <= 0) return;
    context->PushLayer(
        D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), shown),
        nullptr);
    body();
    context->PopLayer();
}

void fluid_look::Reveal(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float head, const std::function<void()>& body) {
    if (head >= 1) {
        body();
        return;
    }
    if (head <= 0) return;
    constexpr float soft = .35f;
    float w = area.right - area.left;
    float edge = area.left + w * head * (1 + soft);
    D2D1_GRADIENT_STOP seen[] = {{0.f, D2D1::ColorF(0, 0, 0, 1)}, {1.f, D2D1::ColorF(0, 0, 0, 0)}};
    auto mask = Linear(context, seen, 2, D2D1::Point2F(edge - w * soft, 0), D2D1::Point2F(edge, 0));
    context->PushLayer(
        D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1, mask.Get()),
        nullptr);
    body();
    context->PopLayer();
}

}  // namespace otb
