#include "ui/FluidLook.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "ui/Fluid.h"
#include "ui/Motion.h"

namespace otb {

namespace {

constexpr float kPi = 3.14159265f;

// The design's colours, turned to the chosen glow.
D2D1_COLOR_F Argb(int a, UINT32 rgb) { return fluid::Tint(D2D1::ColorF(rgb, a / 255.f)); }
D2D1_COLOR_F Argb(int a, int r, int g, int b) { return fluid::Tint(D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f)); }

float Smooth(double a, double b, double x) {
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return float(t * t * (3 - 2 * t));
}

Com<ID2D1LinearGradientBrush> Linear(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count, D2D1_POINT_2F from,
                                     D2D1_POINT_2F to, float opacity = 1) {
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(context->CreateGradientStopCollection(stops, count, collection.Put())))
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), D2D1::BrushProperties(opacity), collection.Get(),
                                           brush.Put());
    return brush;
}

// White, peach and lavender once round, along a line through `centre` turned by `turn`.
Com<ID2D1LinearGradientBrush> Light(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float reach, float turn, float opacity) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, Argb(255, colour::kWhite)},
                                  {.28f, Argb(255, colour::kFluidAmber)},
                                  {.62f, Argb(255, colour::kFluidRose)},
                                  {1.f, Argb(255, colour::kFluidViolet)}};
    float x = std::cos(turn * 2 * kPi) * reach, y = std::sin(turn * 2 * kPi) * reach;
    return Linear(context, stops, 4, D2D1::Point2F(centre.x - x, centre.y - y), D2D1::Point2F(centre.x + x, centre.y + y), opacity);
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

float Round(const D2D1_RECT_F& box, float radius) { return std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2); }

}  // namespace

D2D1_COLOR_F fluid_look::Card(float alpha) { return D2D1::ColorF(colour::kWhite, (style::Day() ? .9f : .13f) * alpha); }
D2D1_COLOR_F fluid_look::Pill(float alpha) {
    return style::Day() ? D2D1::ColorF(colour::kFluidWhite, alpha) : D2D1::ColorF(colour::kFluidInk, alpha);
}
D2D1_COLOR_F fluid_look::Ink(float alpha) {
    return style::Day() ? D2D1::ColorF(colour::kFluidFace, alpha) : D2D1::ColorF(colour::kPaleInk, alpha);
}
D2D1_COLOR_F fluid_look::Faded(float alpha) {
    return style::Day() ? D2D1::ColorF(colour::kFluidMuted, alpha) : D2D1::ColorF(colour::kFluidDarkMuted, alpha);
}

Com<ID2D1LinearGradientBrush> fluid_look::FieldBrush(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, float alpha) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, Argb(255, colour::kFluidTeal)}, {.38f, Argb(255, colour::kFluidNight)}, {.68f, Argb(255, colour::kFluidPlum)}, {1.f, Argb(255, colour::kFluidUmber)}};
    D2D1_GRADIENT_STOP day[] = {{0.f, Argb(255, colour::kFluidCopper)}, {.38f, Argb(255, colour::kFluidPeach)}, {.68f, Argb(255, colour::kFluidApricot)}, {1.f, Argb(255, colour::kFluidShell)}};
    if (style::Day()) return Linear(context, day, 4, D2D1::Point2F(panel.left, panel.top), D2D1::Point2F(panel.right, panel.bottom), alpha);
    return Linear(context, stops, 4, D2D1::Point2F(panel.left, panel.top), D2D1::Point2F(panel.right, panel.bottom), alpha);
}

void fluid_look::Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, ID2D1Geometry* shape, float alpha) {
    if (alpha <= .01f || !shape) return;
    float w = std::max(1.f, panel.right - panel.left), h = std::max(1.f, panel.bottom - panel.top);
    if (auto base = FieldBrush(context, panel, alpha)) context->FillGeometry(shape, base.Get());
    // Pools of light: ember up on the right, teal up on the left, peach low on the left.
    struct Pool {
        float x, y, across, down;
        int a, r, g, b;
    };
    static const Pool day[] = {{.98f, .08f, .92f, .56f, 140, 244, 241, 232}, {.02f, .22f, .74f, .46f, 120, 226, 128, 76}, {.12f, .92f, .82f, .44f, 100, 230, 140, 104}};
    static const Pool night[] = {{.94f, .1f, .8f, .46f, 120, 184, 98, 60}, {.04f, .04f, .66f, .34f, 90, 68, 134, 148}, {.08f, .94f, .74f, .42f, 84, 164, 120, 96}};
    for (const Pool& pool : style::Day() ? day : night) {
        D2D1_GRADIENT_STOP stops[] = {{0.f, Argb(pool.a, pool.r, pool.g, pool.b)}, {.55f, Argb(pool.a / 2, pool.r, pool.g, pool.b)},
                                      {1.f, Argb(0, pool.r, pool.g, pool.b)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1RadialGradientBrush> brush;
        D2D1_POINT_2F at = D2D1::Point2F(panel.left + w * pool.x, panel.top + h * pool.y);
        if (SUCCEEDED(context->CreateGradientStopCollection(stops, 3, collection.Put())))
            context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(at, D2D1::Point2F(), w * pool.across, h * pool.down),
                                               D2D1::BrushProperties(alpha), collection.Get(), brush.Put());
        if (brush) context->FillGeometry(shape, brush.Get());
    }
}

void fluid_look::Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, const D2D1_RECT_F& area, float radius, float alpha) {
    if (area.right - area.left <= 0 || area.bottom - area.top <= 0) return;
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1RoundedRectangleGeometry> shape;
    float r = Round(area, radius);
    if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(area, r, r), shape.Put())))
        Field(context, panel, shape.Get(), alpha);
}

void fluid_look::Thread(ID2D1DeviceContext* context, const D2D1_RECT_F& from, const D2D1_RECT_F& to, bool across, float thickness, float opacity) {
    if (thickness < .6f || opacity <= .01f) return;
    float t = thickness / 2;
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
    // From just inside one piece to just inside the other, pinched in the middle.
    auto point = [across](float along, float side) { return across ? D2D1::Point2F(along, side) : D2D1::Point2F(side, along); };
    float a0 = across ? from.left : from.top, a1 = across ? from.right : from.bottom;
    float b0 = across ? to.left : to.top, b1 = across ? to.right : to.bottom;
    bool forward = b0 + b1 >= a0 + a1;
    float start = forward ? a1 : a0, end = forward ? b0 : b1, into = forward ? 5.f : -5.f;
    float sideFrom = across ? (from.top + from.bottom) / 2 : (from.left + from.right) / 2;
    float sideTo = across ? (to.top + to.bottom) / 2 : (to.left + to.right) / 2;
    float low = across ? from.top : from.left, high = across ? from.bottom : from.right;
    sideFrom = std::clamp(sideTo, std::min(low + t, sideFrom), std::max(high - t, sideFrom));
    float centre = (sideFrom + sideTo) / 2;
    // Flared where it meets each piece, narrow at the waist.
    float flare = t * 1.7f, waist = t * .28f;
    sink->BeginFigure(point(start - into, sideFrom - flare), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddBezier(D2D1::BezierSegment(point(start, centre - waist), point(end, centre - waist), point(end + into, sideTo - flare)));
    sink->AddLine(point(end + into, sideTo + flare));
    sink->AddBezier(D2D1::BezierSegment(point(end, centre + waist), point(start, centre + waist), point(start - into, sideFrom + flare)));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, (style::Day() ? .82f : .4f) * opacity), brush.Put());
    if (!brush) return;
    context->FillGeometry(path.Get(), brush.Get());
}

void fluid_look::Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float thickness, float turn, float opacity) {
    float w = box.right - box.left, h = box.bottom - box.top;
    if (opacity <= .01f || w <= thickness || h <= thickness) return;
    D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    auto brush = Light(context, centre, std::max(w, h) / 2, turn, opacity);
    if (!brush) return;
    float half = thickness / 2, r = std::max(0.f, Round(box, radius) - half);
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half), r, r),
                                  brush.Get(), thickness);
}

void fluid_look::Orb(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, float turn, float opacity) {
    if (opacity <= .01f || radius < 2) return;
    float thickness = radius * .38f;
    float pulse = 1.f + .06f * std::sin(turn * 2 * kPi);
    float r = radius * pulse;
    // Gentle 3D orbital tilt instead of harsh coin collapse.
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    float squeeze = .62f + .38f * std::abs(std::cos(turn * kPi * .65f));
    float tilt = std::sin(turn * kPi * .65f) * 14.f;
    context->SetTransform(D2D1::Matrix3x2F::Scale(squeeze, 1.f, centre) * D2D1::Matrix3x2F::Rotation(tilt, centre) * before);
    // Layered ambient halo around the torus.
    D2D1_GRADIENT_STOP glow[] = {{0.f, Argb(32, colour::kWhite)}, {.48f, Argb(14, colour::kFluidGlint)}, {.72f, Argb(92, colour::kFluidGlint)}, {1.f, Argb(0, colour::kFluidLilac)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> halo;
    float reach = r * 1.75f;
    if (SUCCEEDED(context->CreateGradientStopCollection(glow, 4, collection.Put())))
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(), reach, reach),
                                           D2D1::BrushProperties(opacity), collection.Get(), halo.Put());
    if (halo) context->FillEllipse(D2D1::Ellipse(centre, reach, reach), halo.Get());
    auto ring = Light(context, centre, r, turn, opacity);
    if (ring) {
        context->DrawEllipse(D2D1::Ellipse(centre, r - thickness / 2, r - thickness / 2), ring.Get(), thickness);
    }
    // Dual counter-orbiting specular glints for liquid glass depth.
    Com<ID2D1SolidColorBrush> glint;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, .92f * opacity), glint.Put());
    if (glint) {
        float angle = turn * 2 * kPi - 2.1f, path = r - thickness / 2;
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(centre.x + std::cos(angle) * path, centre.y + std::sin(angle) * path), thickness * .30f, thickness * .30f),
                             glint.Get());
        glint->SetOpacity(.48f * opacity);
        float back = angle + kPi;
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(centre.x + std::cos(back) * path, centre.y + std::sin(back) * path), thickness * .20f, thickness * .20f),
                             glint.Get());
    }
    context->SetTransform(before);
}

void fluid_look::Hollow(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float radius) {
    if (area.right - area.left <= 0 || area.bottom - area.top <= 0) return;
    D2D1_PRIMITIVE_BLEND before = context->GetPrimitiveBlend();
    context->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
    Fill(context, area, Round(area, radius), D2D1::ColorF(colour::kBlack, 0));
    context->SetPrimitiveBlend(before);
}

void fluid_look::Morph(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float ring, const D2D1_RECT_F& box, float corner, float grown, float time,
                       float turn, bool hide, float opacity) {
    auto mix = [grown](float a, float b) { return a + (b - a) * grown; };
    D2D1_RECT_F shape = D2D1::RectF(mix(centre.x - ring, box.left), mix(centre.y - ring, box.top), mix(centre.x + ring, box.right),
                                    mix(centre.y + ring, box.bottom));
    float r = Round(shape, mix(ring, corner));
    if (hide) {
        Com<ID2D1Factory> factory;
        context->GetFactory(factory.Put());
        Com<ID2D1RectangleGeometry> outer;
        Com<ID2D1RoundedRectangleGeometry> inner;
        Com<ID2D1GeometryGroup> group;
        if (factory && SUCCEEDED(factory->CreateRectangleGeometry(D2D1::RectF(box.left - 3, box.top - 3, box.right + 3, box.bottom + 3), outer.Put())) &&
            SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, r, r), inner.Put()))) {
            ID2D1Geometry* both[] = {outer.Get(), inner.Get()};
            if (SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE, both, 2, group.Put()))) {
                Com<ID2D1SolidColorBrush> nothing;
                context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, 0), nothing.Put());
                D2D1_PRIMITIVE_BLEND before = context->GetPrimitiveBlend();
                context->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
                if (nothing) context->FillGeometry(group.Get(), nothing.Get());
                context->SetPrimitiveBlend(before);
            }
        }
    }
    // Still hollow while it travels; what it frames comes through as it settles.
    if (hide && time < .55f) Hollow(context, shape, r);
    float settle = std::clamp(grown, 0.f, 1.f);
    float thickness = ring * .42f + (1.55f - ring * .42f) * settle;
    // Soft outer bloom that dissipates as the morph settles into the panel edge.
    float haloAlpha = opacity * (1.f - settle * .7f) * .36f;
    if (haloAlpha > .01f) Rim(context, shape, r, thickness * 2.6f, turn + .08f, haloAlpha);
    Rim(context, shape, r, thickness, turn, opacity);
}

namespace fluid_look {
static void BuildMembraneEdge(auto& sheet, auto& sink) {
    constexpr float k = .5523f;  // a quarter circle's control reach
    float l = sheet.box.left, t = sheet.box.top;
    float w = std::max(1.f, sheet.box.right - l), h = std::max(1.f, sheet.box.bottom - t);
    float r = l + w, b = t + h;
    float rad = std::clamp(sheet.corner, 0.f, std::min(w, h) / 2);
    auto point = [](float x, float y) { return D2D1::Point2F(x, y); };
    auto curve = [&](D2D1_POINT_2F a, D2D1_POINT_2F c, D2D1_POINT_2F to) { sink->AddBezier(D2D1::BezierSegment(a, c, to)); };
    // The groove, walking along its edge (`u`) and sinking inwards (`n`).
    auto groove = [&](int edge, D2D1_POINT_2F u, D2D1_POINT_2F n) {
        if (sheet.edge != edge || sheet.depth <= .5f) return;
        bool flat = edge == 0 || edge == 3;
        float from = (flat ? l : t) + rad, to = (flat ? r : b) - rad;
        float wide = std::min(sheet.wide, to - from);
        if (wide <= 28) return;
        float deep = std::min(sheet.depth * std::min(1.f, wide / sheet.wide), (flat ? h : w) / 2);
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
    double t = std::clamp((seconds - .08) / .38, 0.0, 1.0);
    // Elastic fluid capsule stretch with gentle settle.
    float k = float(std::min(1.02, SpringPosition(t, .84)));
    float fullW = std::max(1.f, box.right - box.left);
    float narrow = std::min(28.f, fullW);
    float w = std::clamp(narrow + (fullW - narrow) * k, narrow, fullW);
    float breath = (1.f - std::min(1.f, float(t * 2.2))) * 1.4f;
    return D2D1::RectF(box.left, box.top + breath, box.left + w, box.bottom - breath);
}

void fluid_look::Ghost(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    if (opacity <= .01f || box.right - box.left < 3 || box.bottom - box.top < 3) return;
    float r = Round(box, radius);
    Fill(context, box, r, D2D1::ColorF(colour::kWhite, (style::Day() ? .2f : .09f) * opacity));
    // A bright edge with a softer one just inside it.
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, (style::Day() ? .8f : .46f) * opacity), brush.Put());
    if (!brush) return;
    auto inset = [&](float by) { return D2D1::RectF(box.left + by, box.top + by, box.right - by, box.bottom - by); };
    context->DrawRoundedRectangle(D2D1::RoundedRect(inset(.6f), r - .6f, r - .6f), brush.Get(), 1.2f);
    brush->SetOpacity(.34f);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inset(2.6f), std::max(0.f, r - 2.6f), std::max(0.f, r - 2.6f)), brush.Get(), 3);
}

void fluid_look::Wipe(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head) {
    float w = box.right - box.left, h = box.bottom - box.top, r = Round(box, radius);
    if (head <= 0 || w < 3) return;
    constexpr float soft = .26f;
    // Slight angled condensation front sweeps smoothly across the glass pill.
    float at = head * (1 + soft);
    D2D1_GRADIENT_STOP face[] = {{0.f, Pill(1)}, {.72f, Pill(.86f)}, {1.f, Pill(0)}};
    float edge = box.left + w * at;
    float slant = std::min(18.f, h * .28f);
    if (auto brush = Linear(context, face, 3, D2D1::Point2F(edge - w * soft, box.top), D2D1::Point2F(edge, box.top + slant)))
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
    // Soft leading specular wave.
    float fade = Smooth(0, .15, head) * (1 - Smooth(.72, 1, head));
    if (fade <= .01f) return;
    D2D1_POINT_2F centre = D2D1::Point2F(std::clamp(edge - w * soft * .75f, box.left, box.right), (box.top + box.bottom) / 2);
    D2D1_GRADIENT_STOP glow[] = {{0.f, D2D1::ColorF(colour::kWhite, (style::Day() ? .85f : .38f) * fade)},
                                 {.55f, Argb(int(42 * fade), colour::kFluidGlow)},
                                 {1.f, D2D1::ColorF(colour::kWhite, 0)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    float reach = std::max(14.f, h * .95f);
    if (SUCCEEDED(context->CreateGradientStopCollection(glow, 3, collection.Put())))
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(), reach * .75f, reach), collection.Get(), brush.Put());
    if (brush) context->FillEllipse(D2D1::Ellipse(centre, reach * .75f, reach), brush.Get());
}

void fluid_look::Sweep(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head) {
    float w = box.right - box.left, h = box.bottom - box.top;
    if (head <= 0 || head >= 1 || w < 3 || h < 3) return;
    float r = Round(box, radius), half = std::max(18.f, w * .22f);
    float at = box.left - half * .45f + (w + half * 1.5f) * head;
    float strength = Smooth(0, .14, head) * (1 - Smooth(.68, 1, head));
    D2D1_GRADIENT_STOP band[] = {{0.f, D2D1::ColorF(colour::kWhite, 0)},
                                 {.48f, Argb(int(72 * strength), colour::kFluidGlint)},
                                 {.64f, D2D1::ColorF(colour::kWhite, .56f * strength)},
                                 {1.f, D2D1::ColorF(colour::kWhite, 0)}};
    if (auto brush = Linear(context, band, 4, D2D1::Point2F(at - half, box.top), D2D1::Point2F(at + half * .65f, box.top + std::min(22.f, h * .35f))))
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
}

void fluid_look::Arrive(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double seconds, const std::function<void()>& body) {
    if (seconds >= kArriveSeconds) {
        body();
        return;
    }
    if (seconds <= 0) return;
    float rise = float(SpringPosition(std::clamp(seconds / .34, 0.0, 1.0), .84));
    float lift = 7.f * (1.f - rise);
    D2D1_RECT_F shifted = D2D1::RectF(box.left, box.top + lift, box.right, box.bottom + lift);
    float head = float(std::clamp((seconds - .14) / (kArriveSeconds - .14), 0.0, 1.0));
    if (head < 1) Ghost(context, shifted, radius, Smooth(0, .08, seconds) * (1 - Smooth(.48, 1, head)));
    if (head <= 0) return;
    Wipe(context, shifted, radius, head);
    float shown = Smooth(.28, .92, head);
    if (shown <= 0) return;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0, lift) * before);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), shown), nullptr);
    body();
    context->PopLayer();
    context->SetTransform(before);
}

void fluid_look::Reveal(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float head, const std::function<void()>& body) {
    if (head >= 1) {
        body();
        return;
    }
    if (head <= 0) return;
    constexpr float soft = .38f;
    float w = area.right - area.left, edge = area.left + w * head * (1 + soft);
    D2D1_GRADIENT_STOP seen[] = {{0.f, D2D1::ColorF(colour::kBlack, 1)}, {1.f, D2D1::ColorF(colour::kBlack, 0)}};
    auto mask = Linear(context, seen, 2, D2D1::Point2F(edge - w * soft, 0), D2D1::Point2F(edge, 0));
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    float drift = -5.f * (1.f - Smooth(0, .85, head));
    context->SetTransform(D2D1::Matrix3x2F::Translation(drift, 0) * before);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1, mask.Get()),
                       nullptr);
    body();
    context->PopLayer();
    context->SetTransform(before);
}

}  // namespace otb
