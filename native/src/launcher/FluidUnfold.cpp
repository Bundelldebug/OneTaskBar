#include "launcher/FluidUnfold.h"

#include <algorithm>
#include <cmath>

#include "ui/Material.h"
#include "ui/Motion.h"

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
    neck = bud && bud->neck;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), &info);
    LONG bar = info.rcMonitor.bottom - LONG(std::lround(kBarTop * s));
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

float FluidUnfold::Frame(double at) {
    float across, down, formed = 1, pinch, white;
    if (fromPart) {
        across = Spring(0, .34, at, .86);
        down = Spring(.03, .5, at, .84);
        pinch = neck ? 1 - Smooth(.16, .42, at) : 0;
        white = Smooth(0, .05, at) * (1 - Smooth(.08, .3, at)) * .7f;
    } else {
        formed = Smooth(0, .12, at);
        across = Spring(.1, .38, at, .86);
        down = Spring(.2, .6, at, .84);
        pinch = 1 - Smooth(.12, .3, at);
        white = Smooth(0, .04, at) * (1 - Smooth(.1, .34, at));
    }
    float taken = std::clamp(across, 0.f, 1.f);
    across = std::clamp(across, 0.f, 1.06f);
    down = std::clamp(down, 0.f, 1.06f);
    D2D1_RECT_F shape;
    float cx, neckBase;
    if (fromPart) {
        shape = D2D1::RectF(Mix(source.left, panel.left, across), Mix(source.top, panel.top, down), Mix(source.right, panel.right, across),
                            Mix(source.bottom, panel.bottom, down));
        cx = (source.left + source.right) / 2;
        neckBase = source.top + (source.bottom - source.top) * .4f;
    } else {
        // The drop forms on the bar's edge and is pulled up on its neck before it widens.
        cx = (panel.left + panel.right) / 2;
        float size = kOrb * (.35f + .65f * formed), pull = kOrb * .4f * formed * (1 - Smooth(0, .45, std::max(across, down)));
        float top = edge - size - pull;
        shape = D2D1::RectF(Mix(cx - size / 2, panel.left, across), Mix(top, panel.top, down), Mix(cx + size / 2, panel.right, across),
                            Mix(top + size, panel.bottom, down));
        neckBase = edge;
    }
    if (shape.right - shape.left < 2) shape.right = shape.left + 2;
    if (shape.bottom - shape.top < 2) shape.bottom = shape.top + 2;
    float w = shape.right - shape.left, h = shape.bottom - shape.top;
    float corner = fromPart ? Mix(std::min(source.right - source.left, source.bottom - source.top) / 2, radius, std::min(1.f, across)) : radius;
    corner = std::min(corner, std::min(w, h) / 2);
    drawnShape = D2D1::RectF(shape.left - panel.left, shape.top - panel.top, shape.right - panel.left, shape.bottom - panel.top);
    drawnCorner = corner;
    surface.SetGlassShape(shape, corner);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        material::GlassPlate(context, shape, corner, true, legibility);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, white * .85f), brush.Put());
        if (!brush) return;
        if (white > .01f) context->FillRoundedRectangle(D2D1::RoundedRect(shape, corner, corner), brush.Get());
        if (light) light(context, shape, corner);
        // The neck holds the drop to the bar and pinches off as the drop swells.
        if (pinch <= .04f || shape.bottom >= neckBase - 1) return;
        float topHalf = std::min(w * .2f, 7.f) * pinch, baseHalf = std::min(w * .3f, 13.f) * pinch;
        float y0 = shape.bottom - corner * .5f, mid = (y0 + neckBase) / 2;
        Com<ID2D1PathGeometry> path;
        Com<ID2D1GeometrySink> sink;
        Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
        if (!path || FAILED(path->Open(sink.Put()))) return;
        sink->BeginFigure(D2D1::Point2F(cx - topHalf, y0), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(cx + topHalf, y0));
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx + topHalf * .5f, mid), D2D1::Point2F(cx + baseHalf * .4f, mid),
                                            D2D1::Point2F(cx + baseHalf, neckBase)));
        sink->AddLine(D2D1::Point2F(cx - baseHalf, neckBase));
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(cx - baseHalf * .4f, mid), D2D1::Point2F(cx - topHalf * .5f, mid),
                                            D2D1::Point2F(cx - topHalf, y0)));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        brush->SetColor(D2D1::ColorF(1, 1, 1, .28f + white * .55f));
        context->FillGeometry(path.Get(), brush.Get());
    });
    return taken;
}

void FluidUnfold::Hide() { surface.Hide(); }

}  // namespace otb
