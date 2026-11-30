#include "ui/FluidArrival.h"

#include <algorithm>

#include "gfx/FrameClock.h"
#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {
namespace {

constexpr float kBead = 28;

float Smooth(double from, double to, double value) {
    float t = float(std::clamp((value - from) / (to - from), 0.0, 1.0));
    return t * t * (3 - 2 * t);
}

}  // namespace

void FluidArrival::Begin(std::function<void()> paint) {
    Stop();
    if (!style::Fluid() || !style::Animations()) return;
    repaint = std::move(paint);
    at = 0;
    FrameClock::Instance().Run(this, [this](double seconds) {
        at = std::min(kTotal, at + std::min(seconds, .05));
        if (repaint) repaint();
        return at < kTotal;
    });
}

void FluidArrival::Stop() {
    FrameClock::Instance().Stop(this);
    at = kTotal;
}

bool FluidArrival::Running() const { return at < kTotal; }

float FluidArrival::Head() const { return Smooth(.18, .52, at); }

D2D1_RECT_F FluidArrival::Shape(const D2D1_RECT_F& box) const {
    if (!Running()) return box;
    float w = box.right - box.left, h = box.bottom - box.top, bead = std::min({kBead, w, h});
    // Wide first, then tall: the bead stretches into a bar and the bar opens.
    float across = float(SpringPosition(std::clamp(at / .44, 0.0, 1.0), .78));
    float down = float(SpringPosition(std::clamp((at - .05) / .44, 0.0, 1.0), .8));
    float width = std::min(w, bead + (w - bead) * across), height = std::min(h, bead + (h - bead) * down);
    float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    return D2D1::RectF(cx - width / 2, cy - height / 2, cx + width / 2, cy + height / 2);
}

void FluidArrival::Glass(Surface& surface, const D2D1_RECT_F& box, float radius, int legibility) const {
    D2D1_RECT_F shape = Shape(box);
    float round = std::min({radius, (shape.right - shape.left) / 2, (shape.bottom - shape.top) / 2});
    surface.SetGlassShape(shape, round);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        material::GlassPlate(context, shape, round, true, legibility);
        if (Running()) fluid_look::Rim(context, shape, round, 1.4f, float(at) * .9f, 1 - Smooth(.45, kTotal, at));
    });
}

void FluidArrival::Content(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, const std::function<void()>& body) const {
    if (!Running()) {
        body();
        return;
    }
    float head = Head();
    D2D1_RECT_F shape = Shape(box);
    D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    if (head > 0) fluid_look::Reveal(context, box, head, body);
    else context->Clear(D2D1::ColorF(0, 0.f));
    // The ring in the bead, leaving as the content comes.
    float ring = 1 - Smooth(.16, .28, at);
    if (ring > 0) fluid_look::Orb(context, centre, 9, float(at) * 2.6f, ring);
    if (at > .2) fluid_look::Sweep(context, shape, radius, float((at - .2) / (kTotal - .2)));
}

}  // namespace otb
