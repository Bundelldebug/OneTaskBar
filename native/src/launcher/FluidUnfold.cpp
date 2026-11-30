#include "launcher/FluidUnfold.h"

#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {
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
// The film's travel: off the mark without a jolt, fast through the middle and a long soft landing, never past its place
// (a critically damped spring over the span).
float Glide(double start, double end, double at) {
    double t = std::clamp((at - start) / (end - start), 0.0, 1.0);
    return float((1 - (1 + 7.5 * t) * std::exp(-7.5 * t)) / (1 - 8.5 * std::exp(-7.5)));
}

}  // namespace

FluidUnfold::FluidUnfold() : surface(L"One TaskBar · Native unfold", true, true) {}

float FluidUnfold::Content(double at) { return Smooth(.24, .48, at); }

Com<ID2D1Geometry> FluidUnfold::Cut(float ride) const {
    Com<ID2D1Geometry> cut;
    if (!drawn) return cut;
    Com<ID2D1TransformedGeometry> moved;
    Graphics::Instance().D2DFactory()->CreateTransformedGeometry(drawn.Get(), D2D1::Matrix3x2F::Translation(-panel.left, -panel.top - ride), moved.Put());
    if (moved) cut = moved.As<ID2D1Geometry>();
    return cut;
}

void FluidUnfold::Begin(const RECT& box, float corner, const Bud* bud, int level) {
    float s = surface.Scale();
    radius = corner;
    legibility = level;
    fromPart = bud != nullptr;
    fromSheet = bud && bud->sheet;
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
        // The ring waits in the empty outline, then opens into it.
        float shown = Smooth(.14, .2, at), time = float(std::clamp((at - .34) / (kBack - .34), 0.0, 1.0));
        D2D1_POINT_2F centre = D2D1::Point2F((shape.left + shape.right) / 2, (shape.top + shape.bottom) / 2);
        float ring = std::min(11.f, std::min(w, h) * .3f), turn = float(at) * 2.6f;
        if (shown <= 0) return;
        if (time <= 0) fluid_look::Orb(context, centre, ring, turn, shown);
        else if (time < 1)
            fluid_look::Morph(context, centre, ring, panel, radius, float(SpringPosition(time, .86)), 1, turn, false,
                              1 - time);
    });
    return std::clamp(leave, 0.f, 1.f);
}

float FluidUnfold::Frame(double at) {
    if (pill) return PillFrame(at);
    // The film's rise as one smooth shape: a bell leaves the bar, widens into a sheet whose foot flares into the edge it
    // stands on and whose top edge cradles the ring, lands softly and lets go. Closing walks it back.
    float across, down, formed = 1;
    if (fromPart) {
        across = Glide(0, .4, at);
        down = Glide(0, .46, at);
    } else {
        formed = Smooth(0, .07, at);
        across = Glide(.03, .42, at);
        down = Glide(.02, .46, at);
    }
    float taken = std::clamp(across, 0.f, 1.f);

    float cx = (panel.left + panel.right) / 2;
    D2D1_RECT_F from = source;
    float shoulder, foot;
    if (fromPart) {
        shoulder = std::min(source.right - source.left, source.bottom - source.top) / 2;
        foot = -shoulder;
        if (fromSheet) shoulder = radius;
    } else {
        // The bell on the bar's edge.
        float tall = 2 + 52 * formed;
        from = D2D1::RectF(cx - 26, edge - tall, cx + 26, edge);
        shoulder = 26;
        foot = 38 * formed;
    }
    float detach = Smooth(.22, .44, at);
    // Only a dock along the bottom is something the sheet can stand on and flare into.
    bool grounded = !fromSheet && style::dockEdge == 3;
    float rooted = fromPart ? Mix(from.bottom, edge, Smooth(0, .08, at)) : edge;
    fluid_look::Sheet sheet;
    sheet.box = D2D1::RectF(Mix(from.left, panel.left, across), Mix(from.top, panel.top, down), Mix(from.right, panel.right, across),
                            grounded ? Mix(rooted, panel.bottom, detach) : Mix(from.bottom, panel.bottom, down));
    if (sheet.box.right - sheet.box.left < 2) sheet.box.right = sheet.box.left + 2;
    if (sheet.box.bottom - sheet.box.top < 2) sheet.box.bottom = sheet.box.top + 2;
    float w = sheet.box.right - sheet.box.left, h = sheet.box.bottom - sheet.box.top;
    sheet.top = Mix(shoulder, radius, across);
    if (!grounded) sheet.base = fromSheet ? -radius : Mix(-shoulder, -radius, across);
    else sheet.base = Mix(fromPart ? Mix(foot, 36, Smooth(0, .09, at)) : Mix(foot, 36, across), -radius, detach);
    // The groove opens as the sheet leaves its first shape and has closed before it comes to rest. A sheet coming out
    // of the dock carries it on top; one changing into another page carries it on the left, widening as it goes.
    float open = Smooth(.03, .1, at) * (1 - Smooth(.17, .32, at)) * Smooth(70, 130, h);
    if (fromSheet) {
        open = Smooth(.01, .1, at) * (1 - Smooth(.2, .36, at)) * Smooth(70, 130, h);
        sheet.side = 22 * open;
        sheet.sideWidth = Mix(70, 150, Smooth(.02, .24, at));
        sheet.sideAt = (sheet.box.top + sheet.box.bottom) / 2;
    } else {
        sheet.groove = 20 * open;
        sheet.grooveAt = (sheet.box.left + sheet.box.right) / 2;
    }

    D2D1_RECT_F shape = sheet.box;
    float corner = std::max(0.f, std::min(sheet.top, std::min(w, h) / 2));
    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawnCorner = corner;
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        drawn = fluid_look::Membrane(context, sheet);
        if (!drawn) return;
        ID2D1Geometry* geometry = drawn.Get();
        fluid_look::Field(context, shape, geometry, fluid_look::FieldAlpha(legibility));
        Com<ID2D1SolidColorBrush> line;
        float lined = std::max(open, Smooth(.2, .4, at));
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, (style::Day() ? .75f : .1f) * lined), line.Put());
        if (line) context->DrawGeometry(geometry, line.Get(), .8f);
        if (light) light(context, shape, corner);
        // The ring rides in the bell and in the groove, and goes as the groove closes.
        float ring = Smooth(.01, .05, at) * (1 - Smooth(fromSheet ? .22 : .18, fromSheet ? .32 : .27, at));
        float size = std::min(11.f, std::min(w, h) * .3f);
        D2D1_POINT_2F cradle = D2D1::Point2F(sheet.grooveAt, shape.top + Mix(std::min(h / 2, 24.f), sheet.groove - size - 2, open));
        if (fromSheet) cradle = D2D1::Point2F(shape.left + sheet.side - size - 2, sheet.sideAt);
        fluid_look::Orb(context, cradle, size, float(at) * 2.2f, ring);
    });
    if (drawn) surface.SetGlassOutline(drawn.Get());
    return taken;
}

void FluidUnfold::Hide() { surface.Hide(); }

}  // namespace otb
