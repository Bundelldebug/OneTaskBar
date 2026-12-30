#include "launcher/FluidUnfold.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/Draw.h"
#include "ui/FluidLook.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"
#include "ui/Shapes.h"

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

FluidUnfold::FluidUnfold() : surface(L"One TaskBar · unfold", true, true) {}

Com<ID2D1Geometry> FluidUnfold::Cut() const {
    Com<ID2D1Geometry> cut;
    if (!drawn) return cut;
    Com<ID2D1TransformedGeometry> moved;
    Graphics::Instance().D2DFactory()->CreateTransformedGeometry(drawn.Get(), D2D1::Matrix3x2F::Translation(-panel.left, -panel.top), moved.Put());
    if (moved) cut = moved.As<ID2D1Geometry>();
    return cut;
}

void FluidUnfold::Begin(const RECT& box, float corner, const Bud* bud, int level, float density) {
    const auto monitor = MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST);
    surface.SetZoom(density);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    radius = corner;
    legibility = level;
    fromPart = bud != nullptr;
    fromSheet = bud && bud->sheet;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    LONG bar = info.rcMonitor.bottom - LONG(std::lround((kBarTop + style::dockLift) * scale));
    RECT part = bud ? bud->source : RECT{box.left, bar - 1, box.right, bar};
    RECT around;
    UnionRect(&around, &box, &part);
    // Room for the drop above the bar and the spring's overshoot.
    InflateRect(&around, LONG(24 * scale), LONG(40 * scale));
    IntersectRect(&around, &around, &info.rcMonitor);
    // Never the whole monitor: the shell takes such a window for a fullscreen app, and the dock hides from it.
    if (EqualRect(&around, &info.rcMonitor)) around.top += 1;
    auto local = [&](const RECT& r) {
        return D2D1::RectF((r.left - around.left) / scale, (r.top - around.top) / scale, (r.right - around.left) / scale, (r.bottom - around.top) / scale);
    };
    panel = local(box);
    source = local(part);
    searchStart = hasSearchBar ? local(searchFrom) : D2D1_RECT_F{};
    searchEnd = hasSearchBar ? local(searchTo) : D2D1_RECT_F{};
    edge = (bar - around.top) / scale;
    surface.Place(around.left, around.top, around.right - around.left, around.bottom - around.top);
    Frame(0);
    Fade(1);
    if (below) SetWindowPos(surface.Handle(), below, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    surface.Show();
}

// The words are all there when the timeline ends: the popup keeps the last value.
float FluidUnfold::PillContent(double at) const { return Smooth(.24, kTotal - .04, at); }

float FluidUnfold::PillFrame(double at) {
    float cx = (source.left + source.right) / 2;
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

void FluidUnfold::DrawArrivalSearchBar(ID2D1DeviceContext* context, double at) {
    float mk = Spring(0, .38, at, .86);
    float alpha = Smooth(0, .06, at) * (1.f - Smooth(.30, .44, at));
    if (alpha > .01f) {
        D2D1_RECT_F bar = D2D1::RectF(
            Mix(searchStart.left, searchEnd.left, mk), Mix(searchStart.top, searchEnd.top, mk),
            Mix(searchStart.right, searchEnd.right, mk), Mix(searchStart.bottom, searchEnd.bottom, mk));
        float bh = std::max(4.f, bar.bottom - bar.top);
        float br = std::min(22.f, bh * .5f);
        Com<ID2D1SolidColorBrush> fill;
        D2D1_COLOR_F bg = fluid_look::Card();
        bg.a *= alpha;
        if (SUCCEEDED(context->CreateSolidColorBrush(bg, fill.Put())))
            context->FillRoundedRectangle(D2D1::RoundedRect(bar, br, br), fill.Get());
        fluid_look::Rim(context, bar, br, 1.5f, float(at) * 1.1f, alpha * .9f);
        glyphs::Draw(context, "search", material::Text(alpha * .85f), D2D1::Point2F(bar.left + 24.f, (bar.top + bar.bottom) * .5f), 17.f);
    }
}

// The groove is only where the ring is: in the edge it is near, as deep as it is near, and gone with it.
fluid_look::Sheet FluidUnfold::Grooved(const D2D1_RECT_F& shape, float corner, D2D1_POINT_2F ringAt, double at) const {
    fluid_look::Sheet sheet;
    sheet.box = shape;
    sheet.corner = corner;
    float off[4] = {ringAt.y - shape.top, ringAt.x - shape.left, shape.right - ringAt.x, shape.bottom - ringAt.y};
    int nearest = int(std::min_element(off, off + 4) - off);
    float depth = std::clamp(34 - std::max(off[nearest], 11.f), 0.f, 23.f) * (ringTaken ? ringAmount : 1.f);
    sheet.edge = nearest;
    sheet.depth = depth * Smooth(80, 170, std::min(shape.right - shape.left, shape.bottom - shape.top)) * (1 - Smooth(.38, .46, at));
    sheet.at = nearest == 0 || nearest == 3 ? ringAt.x : ringAt.y;
    return sheet;
}

void FluidUnfold::ApplyArrivalShape(double& at, D2D1_POINT_2F& home, D2D1_RECT_F& shape, float& corner, D2D1_POINT_2F& drop) {
    if (shape.bottom - shape.top < 2) shape.bottom = shape.top + 2;
    float w = shape.right - shape.left, h = shape.bottom - shape.top;
    corner = std::max(0.f, std::min(corner, std::min(w, h) / 2));

    // The ring: in the drop at first, then at its own place in the sheet, then wherever the panel has taken it.
    D2D1_POINT_2F ringAt = home;
    if (ringTaken) ringAt = D2D1::Point2F(panel.left + ring.x, panel.top + ring.y);
    else if (!fromSheet && !ringHome) {
        float in = Smooth(.12, .22, at);
        ringAt = D2D1::Point2F(Mix(drop.x, home.x, in), Mix(drop.y, home.y, in));
    }
    const fluid_look::Sheet sheet = Grooved(shape, corner, ringAt, at);

    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawnCorner = corner;
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        drawn = fluid_look::Membrane(context, sheet);
        if (!drawn) return;
        ID2D1Geometry* geometry = drawn.Get();
        fluid_look::Field(context, shape, geometry, fluid_look::FieldAlpha(legibility));
        Com<ID2D1SolidColorBrush> line;
        float lined = std::max(Smooth(.04, .12, at), Smooth(.2, .4, at));
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, (style::Day() ? .75f : .1f) * lined), line.Put());
        if (line) context->DrawGeometry(geometry, line.Get(), .8f);
        // Liquid rim wave and subtle surface sheen during expansion settle.
        float settleRim = Smooth(.22, .38, at) * (1 - Smooth(.40, kTotal, at));
        if (settleRim > .01f) fluid_look::Rim(context, shape, corner, 1.7f, float(at) * 1.25f, settleRim * .82f);
        float sweep = float(std::clamp((at - .16) / .28, 0.0, 1.0));
        if (sweep > 0 && sweep < 1) fluid_look::Sweep(context, shape, corner, sweep);
        if (light) light(context, shape, corner);
        if (fromSheet && hasSearchBar) {
            DrawArrivalSearchBar(context, at);
        }
        if (!ringTaken) fluid_look::Orb(context, ringAt, std::min(12.f, std::min(w, h) * .32f), float(at) * 2.4f, ringHome ? Smooth(.16, .26, at) : Smooth(.01, .06, at));
    });
}

void FluidUnfold::DrawPlainSearchBar(ID2D1DeviceContext* context, double at, float k) {
    float alpha = 1.f - Smooth(.30, .44, at);
    if (alpha > .01f) {
        D2D1_RECT_F bar = D2D1::RectF(
            Mix(searchStart.left, searchEnd.left, k), Mix(searchStart.top, searchEnd.top, k),
            Mix(searchStart.right, searchEnd.right, k), Mix(searchStart.bottom, searchEnd.bottom, k));
        float bh = std::max(4.f, bar.bottom - bar.top);
        float br = std::min(22.f, bh * .5f);
        Com<ID2D1SolidColorBrush> brush;
        D2D1_COLOR_F fillCol = style::Day() ? D2D1::ColorF(colour::kWhite, .72f * alpha) : D2D1::ColorF(colour::kWhite, .09f * alpha);
        if (SUCCEEDED(context->CreateSolidColorBrush(fillCol, brush.Put()))) {
            context->FillRoundedRectangle(D2D1::RoundedRect(bar, br, br), brush.Get());
            D2D1_COLOR_F rimCol = D2D1::ColorF(colour::kFieldFocus, .65f * alpha);
            brush->SetColor(rimCol);
            context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(bar, .5f, .5f), std::max(1.f, br - .5f), std::max(1.f, br - .5f)), brush.Get(), 1.1f);
        }
        glyphs::Draw(context, "search", material::Text(alpha * .82f), D2D1::Point2F(bar.left + 24.f, (bar.top + bar.bottom) * .5f), 17.f);
    }
}

float FluidUnfold::UpdatePanelShape(double& at) {
    const float k = fromSheet ? Spring(0, .38, at, .86) : Glide(0, .44, at);
    const auto shape = D2D1::RectF(Mix(source.left, panel.left, k), Mix(source.top, panel.top, k),
                                   Mix(source.right, panel.right, k), Mix(source.bottom, panel.bottom, k));
    drawnCorner = std::min(radius, std::min(shape.right - shape.left, shape.bottom - shape.top) / 2);
    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawn = Squircle(shape, drawnCorner, 2.6);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        const float changed = fromSheet ? Smooth(.02, .22, at) : 1.f;
        auto fill = [&](D2D1_COLOR_F colour, float share) {
            if (share <= 0) return;
            colour.a *= share;
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(colour, brush.Put());
            if (brush && drawn) context->FillGeometry(drawn.Get(), brush.Get());
        };
        if (!solid || changed < 1) material::GlassPlate(context, shape, drawnCorner, true, legibility);
        if (fromSolid && fromSheet) fill(fromColour, solid ? 1.f : 1 - changed);
        if (solid) fill(plainColour, changed);
        if (fromSheet && hasSearchBar && drawBar) {
            drawBar(context, D2D1::RectF(Mix(searchStart.left, searchEnd.left, k), Mix(searchStart.top, searchEnd.top, k),
                                         Mix(searchStart.right, searchEnd.right, k), Mix(searchStart.bottom, searchEnd.bottom, k)));
        } else if (fromSheet && hasSearchBar) {
            DrawPlainSearchBar(context, at, k);
        }
    });
    if (drawn) surface.SetGlassOutline(drawn.Get());
    return k;
}

float FluidUnfold::Frame(double at) {
    if (plain) return UpdatePanelShape(at);
    if (pill) return PillFrame(at);
    // Out of the dock part comes only a drop with the ring in it. It rises clear of the bar and opens into the panel
    // there: nothing wider than the part ever hangs on it. A sheet taking another's place changes shape straight over.
    D2D1_POINT_2F home = D2D1::Point2F(panel.left + waitAt.x, panel.top + waitAt.y);
    D2D1_RECT_F shape;
    float corner, taken, across;
    D2D1_POINT_2F drop = home;
    if (fromSheet) {
        across = Spring(0, .38, at, .86);
        float down = Spring(0, .42, at, .88);
        shape = D2D1::RectF(Mix(source.left, panel.left, across), Mix(source.top, panel.top, down), Mix(source.right, panel.right, across),
                            Mix(source.bottom, panel.bottom, down));
        corner = radius;
        taken = across;
    } else {
        float rise = Spring(0, .20, at, .88);
        across = Spring(.11, .42, at, .82);
        float down = Spring(.13, .45, at, .86);
        D2D1_POINT_2F from = fromPart ? D2D1::Point2F((source.left + source.right) / 2, (source.top + source.bottom) / 2) :
                                        D2D1::Point2F((panel.left + panel.right) / 2, edge);
        float inX = std::clamp(home.x, panel.left + 22, std::max(panel.left + 22, panel.right - 22));
        float inY = std::clamp(home.y, panel.top + 22, std::max(panel.top + 22, panel.bottom - 22));
        drop = D2D1::Point2F(Mix(from.x, inX, rise), Mix(from.y, inY, rise));
        // Fluid aspect squash-stretch as the droplet lifts off before blooming wide.
        float size = Mix(14, 36, Smooth(0, .12, at));
        float stretch = 1.f + .18f * Smooth(.03, .11, at) * (1.f - Smooth(.12, .22, at));
        float rx = (size / 2) / stretch, ry = (size / 2) * stretch;
        shape = D2D1::RectF(Mix(drop.x - rx, panel.left, across), Mix(drop.y - ry, panel.top, down), Mix(drop.x + rx, panel.right, across),
                            Mix(drop.y + ry, panel.bottom, down));
        corner = Mix(size / 2, radius, std::min(1.f, across));
        taken = rise;
    }
    if (shape.right - shape.left < 2) shape.right = shape.left + 2;
    ApplyArrivalShape(at, home, shape, corner, drop);
    if (drawn) surface.SetGlassOutline(drawn.Get());
    return taken;
}

void FluidUnfold::Hide() {
    surface.Hide();
    surface.ReleaseHiddenDrawing();
}

void FluidUnfold::Fade(float opacity) {
    surface.SetPlateOpacity(opacity);
    surface.SetBackdropOpacity(opacity);
}

}  // namespace otb
