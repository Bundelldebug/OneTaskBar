#include "dock/DuoStatus.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "ui/Draw.h"

namespace otb {

namespace {

constexpr float kPi = 3.14159265f, kRing = 12.7f;
const D2D1_POINT_2F kCentre{16, 18};

D2D1_POINT_2F At(float degrees) {
    float angle = degrees * kPi / 180;
    return D2D1::Point2F(kCentre.x + kRing * std::cos(angle), kCentre.y + kRing * std::sin(angle));
}

ID2D1StrokeStyle* RoundCaps() {
    static Com<ID2D1StrokeStyle> made = [] {
        Com<ID2D1StrokeStyle> style;
        auto properties = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
        Graphics::Instance().D2DFactory()->CreateStrokeStyle(properties, nullptr, 0, style.Put());
        return style;
    }();
    return made.Get();
}

// The upper ring: up to 75 degrees on each side of the number, `value` of the 150 lit from the left.
Com<ID2D1PathGeometry> Gauge(float value) {
    float sweep = std::clamp(value, 0.f, 1.f) * 150;
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return path;
    auto segment = [&](float start, float part) {
        if (part <= 0) return;
        sink->BeginFigure(At(start), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(At(start + part), D2D1::SizeF(kRing, kRing), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
    };
    segment(150, std::min(75.f, sweep));
    segment(315, std::max(0.f, sweep - 75));
    sink->Close();
    return path;
}

D2D1_COLOR_F Faded(D2D1_COLOR_F colour, float alpha) {
    colour.a *= alpha;
    return colour;
}

D2D1_COLOR_F Rgb(unsigned value) {
    return D2D1::ColorF(((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f);
}

// Plugging in: the ring fills with a bright head, two ripples leave the gauge, and the bolt pops in and settles.
void Pulse(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush, const DuoState& state, float phase, float growth,
           ID2D1PathGeometry* fill) {
    D2D1_COLOR_F accent = Rgb(state.darkDock ? colour::kGaugePoweredDark : colour::kGaugePowered);
    brush->SetColor(Faded(accent, std::clamp((1 - phase) / .25f, 0.f, 1.f)));
    context->DrawGeometry(fill, brush, 1.9f, RoundCaps());
    for (int ripple = 0; ripple < 2; ++ripple) {
        float t = (phase - ripple * .18f) / .7f;
        if (t <= 0 || t >= 1) continue;
        float eased = 1 - (1 - t) * (1 - t);
        brush->SetColor(Faded(accent, .55f * (1 - t)));
        context->DrawEllipse(D2D1::Ellipse(kCentre, 7 + 7 * eased, 7 + 7 * eased), brush, 1.3f * (1 - t) + .3f);
    }
    float sweep = std::max(0, state.level) / 100.f * 150 * growth;
    if (sweep > 0 && phase < .8f) {
        float angle = sweep <= 75 ? 150 + sweep : 315 + (sweep - 75);
        brush->SetColor(Faded(accent, std::min(1.f, (.8f - phase) / .2f)));
        context->FillEllipse(D2D1::Ellipse(At(angle), 2.3f, 2.3f), brush);
    }
    float pop = std::min(1.f, phase / .35f), bounce = 1 + .45f * std::sin(kPi * pop) * (1 - pop * .4f);
    float size = 9.5f * (phase < .35f ? bounce * pop : 1 + .08f * std::sin(kPi * std::min(1.f, (phase - .35f) / .4f)));
    // A glyph is drawn two DIPs smaller than asked.
    if (size > .5f)
        glyphs::Draw(context, "bolt", Faded(accent, std::min(1.f, phase / .12f)), D2D1::Point2F(16, 5.3f), size + 2);
}

}  // namespace

float DuoPulse(double seconds) {
    if (seconds >= 2.2) return -1;
    double left = 1 - std::clamp(seconds / 2.2, 0.0, 1.0);
    return float(1 - left * left * left);
}

void DrawDuoStatus(ID2D1DeviceContext* context, D2D1_POINT_2F corner, const DuoState& state, float phase) {
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Translation(corner.x, corner.y) * outer);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(state.ink, brush.Put());
    if (state.level >= 0) {
        if (brush) {
            D2D1_COLOR_F warning = Rgb(colour::kWarningRed);
            D2D1_COLOR_F colour = state.powered ? Rgb(state.darkDock ? colour::kGaugePoweredDark : colour::kGaugePowered) : state.low ? warning : state.ink;
            auto track = Gauge(1);
            brush->SetColor(Faded(state.ink, .22f));
            context->DrawGeometry(track.Get(), brush.Get(), 1.9f, RoundCaps());
            bool pulsing = phase >= 0;
            float growth = pulsing ? std::min(1.f, phase / .75f) : 1;
            auto fill = Gauge(std::max(0, state.level) / 100.f * growth);
            brush->SetColor(colour);
            context->DrawGeometry(fill.Get(), brush.Get(), 1.9f, RoundCaps());
            if (pulsing) {
                Pulse(context, brush.Get(), state, phase, growth, fill.Get());
            } else {
                draw::Label(context, std::to_wstring(std::min(100, state.level)), 8.5f, DWRITE_FONT_WEIGHT_BOLD, Align::Center,
                            D2D1::RectF(6, 0, 26, 10.6f), state.low ? warning : state.ink, false);
            }
        }
        if (!state.network.empty())
            glyphs::Draw(context, state.network, Faded(state.ink, state.networkAlpha), kCentre, 16, &state.mark);
        if (brush) {
            for (int i = 0; i < 4; ++i) {
                brush->SetColor(Faded(state.ink, i < state.dots ? 1.f : .24f));
                context->FillEllipse(D2D1::Ellipse(At(120 - i * 20.f), 1.5f, 1.5f), brush.Get());
            }
        }
    } else {
        // Without a battery gauge, use the full 32 x 34 box instead of leaving the upper ring area empty.
        if (!state.network.empty())
            glyphs::Draw(context, state.network, Faded(state.ink, state.networkAlpha), D2D1::Point2F(16, 12.5f), 24, &state.mark);
        if (brush) {
            const float dotY = state.network.empty() ? 17.f : 28.f;
            for (int i = 0; i < 4; ++i) {
                brush->SetColor(Faded(state.ink, i < state.dots ? 1.f : .24f));
                context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(5.5f + i * 7.f, dotY), 2.f, 2.f), brush.Get());
            }
        }
    }
    context->SetTransform(outer);
}

}  // namespace otb
