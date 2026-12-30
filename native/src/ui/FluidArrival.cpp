#include "ui/FluidArrival.h"
#include "gfx/Colours.h"

#include <algorithm>

#include "gfx/FrameClock.h"
#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {
namespace {

constexpr float kBead = 26;
constexpr float kGroove = 14;

float Smooth(double from, double to, double value) {
    float t = float(std::clamp((value - from) / (to - from), 0.0, 1.0));
    return t * t * (3 - 2 * t);
}

}  // namespace

void FluidArrival::Begin(std::function<void()> paint) {
    Stop();
    if (!style::Animations()) return;
    plain = !style::FluidMotion();
    repaint = std::move(paint);
    at = 0;
    FrameClock::Instance().Run(this, [this](double seconds) {
        at = std::min(Total(), at + std::min(seconds, .05 * FrameClock::Instance().Pace()) * style::Pace());
        if (repaint) repaint();
        return at < Total();
    });
}

void FluidArrival::Stop() {
    FrameClock::Instance().Stop(this);
    at = Total();
    if (faded) {
        faded->SetPlateOpacity(1);
        faded->SetBackdropOpacity(1);
        faded = nullptr;
    }
}

bool FluidArrival::Running() const { return at < Total(); }

float FluidArrival::Head() const { return plain ? Smooth(0, .2, at) : Smooth(.1, .34, at); }

D2D1_RECT_F FluidArrival::Shape(const D2D1_RECT_F& box) const {
    if (!Running()) return box;
    if (plain) {
        // from 94 %, a soft spring to its size about the middle.
        float k = float(SpringPosition(std::clamp(at / .24, 0.0, 1.0), .86));
        float scale = .94f + .06f * k;
        float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
        float hw = (box.right - box.left) / 2 * scale, hh = (box.bottom - box.top) / 2 * scale;
        return D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
    }
    float w = box.right - box.left, h = box.bottom - box.top, bead = std::min({kBead, w, h});
    // Elastic droplet bloom: wide stretch first with liquid spring, then tall sheet unfurls smoothly.
    float across = float(SpringPosition(std::clamp(at / .34, 0.0, 1.0), .78));
    float down = float(SpringPosition(std::clamp((at - .035) / .38, 0.0, 1.0), .84));
    float width = std::min(w, bead + (w - bead) * std::min(1.03f, across));
    float height = std::min(h, bead + (h - bead) * std::min(1.02f, down));
    float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2 + 6.f * (1.f - Smooth(0, .28, at));
    return D2D1::RectF(cx - width / 2, cy - height / 2, cx + width / 2, cy + height / 2);
}

float FluidArrival::Grooved() const { return Smooth(.03, .1, at) * (1 - Smooth(.18, .34, at)); }

fluid_look::Sheet FluidArrival::Outline(const D2D1_RECT_F& box, float radius) const {
    fluid_look::Sheet sheet;
    sheet.box = Shape(box);
    float w = sheet.box.right - sheet.box.left, h = sheet.box.bottom - sheet.box.top;
    float round = std::min({radius, w / 2, h / 2});
    sheet.corner = round;
    // Only a popup with room for it is carved.
    if (box.right - box.left >= 120 && box.bottom - box.top >= 40) {
        sheet.depth = kGroove * Grooved();
        sheet.at = (sheet.box.left + sheet.box.right) / 2;
    }
    return sheet;
}

void FluidArrival::Glass(Surface& surface, const D2D1_RECT_F& box, float radius, int legibility) const {
    if (!Running() || plain) {
        const D2D1_RECT_F shape = Shape(box);
        float round = std::min({radius, (shape.right - shape.left) / 2, (shape.bottom - shape.top) / 2});
        surface.SetGlassShape(shape, round);
        surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, shape, round, true, legibility); });
        if (Running()) {
            surface.SetPlateOpacity(Head());
            surface.SetBackdropOpacity(Head());
            faded = &surface;
        } else if (faded == &surface) {
            surface.SetPlateOpacity(1);
            surface.SetBackdropOpacity(1);
            faded = nullptr;
        }
        return;
    }
    fluid_look::Sheet sheet = Outline(box, radius);
    Com<ID2D1PathGeometry> outline;
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        outline = fluid_look::Membrane(context, sheet);
        if (!outline) return;
        fluid_look::Field(context, sheet.box, outline.Get(), fluid_look::FieldAlpha(legibility));
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, style::Day() ? .75f : .1f), line.Put());
        if (line) context->DrawGeometry(outline.Get(), line.Get(), .8f);
        // Sweeping iridescent contour shimmer + surface sheen as the membrane settles.
        float rim = Smooth(.14, .32, at) * (1 - Smooth(.34, kTotal, at));
        if (rim > .01f) fluid_look::Rim(context, sheet.box, sheet.corner, 1.8f, float(at) * 1.15f, rim * .88f);
        float sweep = float(std::clamp((at - .16) / .28, 0.0, 1.0));
        if (sweep > 0 && sweep < 1) fluid_look::Sweep(context, sheet.box, sheet.corner, sweep);
    });
    if (outline) surface.SetGlassOutline(outline.Get());
}

void FluidArrival::DrawArrivalSheet(ID2D1DeviceContext*& context, auto& body, auto& sheet, float& head) const {
    // Cut by the liquid membrane, gently scaling and rising into place.
    if (Com<ID2D1PathGeometry> outline = fluid_look::Membrane(context, sheet)) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), head), nullptr);
        D2D1_MATRIX_3X2_F outer;
        context->GetTransform(&outer);
        float scale = .965f + .035f * head;
        D2D1_POINT_2F mid = D2D1::Point2F((sheet.box.left + sheet.box.right) / 2, (sheet.box.top + sheet.box.bottom) / 2);
        context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, mid) * D2D1::Matrix3x2F::Translation(0, 10 * (1 - head)) * outer);
        body();
        context->SetTransform(outer);
        context->PopLayer();
    }
}

void FluidArrival::Content(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, const std::function<void()>& body) const {
    if (!Running()) {
        body();
        return;
    }
    if (plain) {
        const D2D1_RECT_F shape = Shape(box);
        float round = std::min({radius, (shape.right - shape.left) / 2, (shape.bottom - shape.top) / 2});
        float scale = (shape.right - shape.left) / std::max(1.f, box.right - box.left);
        context->Clear(D2D1::ColorF(colour::kBlack, 0.f));
        Com<ID2D1RoundedRectangleGeometry> clip;
        Com<ID2D1Factory> factory;
        context->GetFactory(factory.Put());
        if (factory) factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, round, round), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), Head()), nullptr);
        D2D1_MATRIX_3X2_F outer;
        context->GetTransform(&outer);
        context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2)) * outer);
        body();
        context->SetTransform(outer);
        context->PopLayer();
        return;
    }
    fluid_look::Sheet sheet = Outline(box, radius);
    float head = Head();
    context->Clear(D2D1::ColorF(colour::kBlack, 0.f));
    if (head > 0) {
        DrawArrivalSheet(context, body, sheet, head);
    }
    // The ring in the bead, going up into the groove and leaving with it.
    float ring = Smooth(0, .04, at) * (1 - Smooth(.18, .3, at));
    if (ring > 0) {
        float middle = (box.top + box.bottom) / 2;
        float y = sheet.depth > 0 || box.bottom - box.top >= 40 ? middle + (sheet.box.top + sheet.depth - 9 - middle) * Smooth(.02, .12, at) : middle;
        fluid_look::Orb(context, D2D1::Point2F((box.left + box.right) / 2, y), 8, float(at) * 2.6f, ring);
    }
}

}  // namespace otb
