#include "launcher/FluidUnfold.h"

#include <algorithm>
#include <cmath>

#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr float kOrb = 30;
// The dock's top above the screen's bottom (its 44 pill, 12 up).
constexpr float kBarTop = 56;

float Smooth(double a, double b, double x) {
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return float(t * t * (3 - 2 * t));
}
// FluidBud.Spring: the island's spring over a span of the timeline.
float Spring(double start, double end, double at, double damping) {
    return float(SpringPosition(std::clamp((at - start) / (end - start), 0.0, 1.0), damping));
}
float Mix(float a, float b, float t) { return a + (b - a) * t; }

}  // namespace

FluidUnfold::FluidUnfold() : surface(L"One TaskBar · Native unfold", true, true) {}

float FluidUnfold::Content(double at) { return Smooth(.24, .48, at); }

float FluidUnfold::Wave(double at) const {
    // Out of a dock part the front starts earlier than out of the drop.
    double start = fromPart ? .24 : .32, span = fromPart ? .24 : .22;
    return at < start ? -1.f : float(std::min(1.0, (at - start) / span));
}

void FluidUnfold::Begin(const RECT& box, float corner, const Bud* bud, int level) {
    float s = surface.Scale();
    radius = corner;
    legibility = level;
    fromPart = bud != nullptr;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), &info);
    LONG bar = info.rcMonitor.bottom - LONG(std::lround((kBarTop + style::dockLift) * s));
    RECT part = bud ? bud->source : RECT{box.left, bar - 1, box.right, bar};
    RECT around;
    UnionRect(&around, &box, &part);
    // Room for the drop above the bar and the spring's overshoot.
    InflateRect(&around, LONG(24 * s), LONG(40 * s));
    IntersectRect(&around, &around, &info.rcMonitor);
    auto local = [&](const RECT& r) {
        return D2D1::RectF((r.left - around.left) / s, (r.top - around.top) / s, (r.right - around.left) / s, (r.bottom - around.top) / s);
    };
    panel = local(box);
    source = local(part);
    edge = (bar - around.top) / s;
    surface.Place(around.left, around.top, around.right - around.left, around.bottom - around.top);
    Frame(0);
    surface.Show();
}

float FluidUnfold::PillContent(double at) const { return Smooth(.4, .6, at); }

float FluidUnfold::PillFrame(double at) {
    float cx = (source.left + source.right) / 2, base = source.top + (source.bottom - source.top) * .4f;
    // 0 - .14: the drop leaves the part; .1 - .3: it grows into the popup's place; .34 on: the front fills it.
    float leave = Spring(0, .2, at, 1), grow = Spring(.1, .34, at, .86);
    float dot = 8 + 10 * Smooth(0, .1, at);
    float x = Mix(cx, (panel.left + panel.right) / 2, grow), y = Mix(source.top + 2 - 16 * leave, (panel.top + panel.bottom) / 2, grow);
    float w = std::max(2.f, Mix(dot, panel.right - panel.left, grow)), h = std::max(2.f, Mix(dot, panel.bottom - panel.top, grow));
    D2D1_RECT_F shape = D2D1::RectF(x - w / 2, y - h / 2, x + w / 2, y + h / 2);
    float corner = std::min(std::min(w, h) / 2, radius);
    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawnCorner = corner;
    float solid = 1 - Smooth(.12, .26, at);
    float head = float(std::clamp((at - .3) / (kBack - .3), 0.0, 1.0));
    surface.SetGlassShape(shape, corner);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> white;
        context->CreateSolidColorBrush(fluid_look::Pill(), white.Put());
        if (!white) return;
        fluid_look::Ghost(context, shape, corner, (1 - solid) * (1 - Smooth(.5, 1, head)));
        if (solid > .01f) {
            white->SetOpacity(solid);
            context->FillRoundedRectangle(D2D1::RoundedRect(shape, corner, corner), white.Get());
        }
        fluid_look::Wipe(context, shape, corner, head);
        // The ring waits in the empty outline, then becomes the circle round the sender's picture.
        float shown = Smooth(.14, .2, at), time = float(std::clamp((at - .34) / (kBack - .34), 0.0, 1.0));
        D2D1_POINT_2F centre = D2D1::Point2F((shape.left + shape.right) / 2, (shape.top + shape.bottom) / 2);
        float ring = std::min(11.f, std::min(w, h) * .3f), turn = float(at) * 2.6f;
        bool marked = mark.right > mark.left;
        // With a picture to become, it waits where the picture goes.
        if (marked)
            centre = D2D1::Point2F(Mix(centre.x, panel.left + (mark.left + mark.right) / 2, grow), Mix(centre.y, panel.top + (mark.top + mark.bottom) / 2, grow));
        D2D1_RECT_F to = marked ? D2D1::RectF(panel.left + mark.left, panel.top + mark.top, panel.left + mark.right, panel.top + mark.bottom) : panel;
        if (shown <= 0) return;
        if (time <= 0) fluid_look::Orb(context, centre, ring, turn, shown);
        else if (time < 1)
            fluid_look::Morph(context, centre, ring, to, marked ? (to.bottom - to.top) / 2 : radius, float(SpringPosition(time, .86)), 1, turn, false,
                              marked ? 1.f : 1 - time);
    });
    return std::clamp(leave, 0.f, 1.f);
}

float FluidUnfold::Frame(double at) {
    if (pill) return PillFrame(at);
    float across, down, formed = 1;
    if (fromPart) {
        across = Spring(0, .34, at, .86);
        down = Spring(.03, .5, at, .84);
    } else {
        formed = Smooth(0, .12, at);
        across = Spring(.12, .38, at, .86);
        down = Spring(.18, .56, at, .84);
    }
    float taken = std::clamp(across, 0.f, 1.f);
    across = std::clamp(across, 0.f, 1.06f);
    down = std::clamp(down, 0.f, 1.06f);
    D2D1_RECT_F shape;
    if (fromPart) {
        shape = D2D1::RectF(Mix(source.left, panel.left, across), Mix(source.top, panel.top, down), Mix(source.right, panel.right, across),
                            Mix(source.bottom, panel.bottom, down));
    } else {
        // The dome rises out of the bar's edge, wide and low, and is drawn up into the sheet.
        float cx = (panel.left + panel.right) / 2;
        float tall = kOrb * 1.5f * formed, wide = kOrb * (1.6f + 2.2f * formed);
        D2D1_RECT_F dome = D2D1::RectF(cx - wide / 2, edge - tall, cx + wide / 2, edge);
        shape = D2D1::RectF(Mix(dome.left, panel.left, across), Mix(dome.top, panel.top, down), Mix(dome.right, panel.right, across),
                            Mix(dome.bottom, panel.bottom, down));
    }
    if (shape.right - shape.left < 2) shape.right = shape.left + 2;
    if (shape.bottom - shape.top < 2) shape.bottom = shape.top + 2;
    float w = shape.right - shape.left, h = shape.bottom - shape.top;
    float corner = fromPart ? Mix(std::min(source.right - source.left, source.bottom - source.top) / 2, radius, std::min(1.f, across))
                            : Mix(kOrb * .75f, radius, std::min(1.f, std::max(0.f, across)));
    corner = std::min(corner, std::min(w, h) / 2);
    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawnCorner = corner;
    surface.SetGlassShape(shape, corner);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        fluid_look::Field(context, shape, shape, corner, fluid_look::FieldAlpha(legibility));
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, (style::Day() ? .75f : .1f) * Smooth(.3, .5, at)), line.Put());
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(shape, corner, corner), line.Get(), .8f);
        if (light) light(context, shape, corner);
        // The ring waits in the membrane while it takes its shape.
        float ring = Wave(at) < 0 ? Smooth(.02, .09, at) : 0;
        float size = std::min(11.f, std::min(w, h) * .3f);
        // It starts high in the dome and settles where it will wait.
        float settle = Smooth(.1, .24, at);
        D2D1_POINT_2F from = D2D1::Point2F((shape.left + shape.right) / 2, shape.top + std::min(h / 2, 34.f));
        D2D1_POINT_2F to = D2D1::Point2F(Mix(shape.left, shape.right, waitAt.x / std::max(1.f, panel.right - panel.left)),
                                         Mix(shape.top, shape.bottom, waitAt.y / std::max(1.f, panel.bottom - panel.top)));
        fluid_look::Orb(context, D2D1::Point2F(Mix(from.x, to.x, settle), Mix(from.y, to.y, settle)), size, float(at) * 2.2f, ring);
    });
    return taken;
}

void FluidUnfold::Hide() { surface.Hide(); }

}  // namespace otb
