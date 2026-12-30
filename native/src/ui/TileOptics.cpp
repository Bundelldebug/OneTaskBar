#include "ui/TileOptics.h"
#include "gfx/Colours.h"
#include "ui/Style.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"

namespace otb {

namespace {

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

// A WPF LinearGradientBrush in the box's own units.
Com<ID2D1LinearGradientBrush> Linear(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const D2D1_GRADIENT_STOP* stops, UINT32 count,
                                     D2D1_POINT_2F from, D2D1_POINT_2F to) {
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, count, collection.Put()))) return brush;
    float w = box.right - box.left, h = box.bottom - box.top;
    context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left + w * from.x, box.top + h * from.y),
                                                                           D2D1::Point2F(box.left + w * to.x, box.top + h * to.y)),
                                       collection.Get(), brush.Put());
    return brush;
}

// A RadialGradientBrush fading to clear, centre and reach as fractions of the box.
Com<ID2D1RadialGradientBrush> Radial(ID2D1DeviceContext* context, const D2D1_RECT_F& box, D2D1_COLOR_F colour, float cx, float cy, float rx, float ry) {
    D2D1_COLOR_F clear = colour;
    clear.a = 0;
    D2D1_GRADIENT_STOP stops[] = {{0.f, colour}, {1.f, clear}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, 2, collection.Put()))) return brush;
    float w = box.right - box.left, h = box.bottom - box.top;
    context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(box.left + w * cx, box.top + h * cy), D2D1::Point2F(), w * rx, h * ry),
                                       collection.Get(), brush.Put());
    return brush;
}

D2D1_ROUNDED_RECT Rounded(const D2D1_RECT_F& box, float radius) {
    float r = std::clamp(radius, 0.f, std::min(box.right - box.left, box.bottom - box.top) / 2);
    return D2D1::RoundedRect(box, r, r);
}

}  // namespace

void optics::LiquidEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    float w = box.right - box.left, h = box.bottom - box.top;
    if (w < 24 || h < 24) return;
    constexpr int rings = 5;
    constexpr float ring = 1.5f;
    for (int i = rings - 1; i >= 0; --i) {
        float inset = ring * (i + .5f);
        if (w <= inset * 2 || h <= inset * 2) continue;
        float u = (i + .5f) / rings, weight = 1 - std::sqrt(u * (2 - u));
        int strong = int(std::lround(62 * weight)), weak = int(std::lround(16 * weight));
        int r = i == 0 ? 214 : 255, g = i == 0 ? 232 : i == 1 ? 236 : 255, b = i == 1 ? 214 : 255;
        D2D1_GRADIENT_STOP stops[] = {{0.f, Argb(strong, r, g, b)}, {.5f, Argb(weak, r, g, b)}, {1.f, Argb(strong * 2 / 3, r, g, b)}};
        D2D1_RECT_F inner = D2D1::RectF(box.left + inset, box.top + inset, box.right - inset, box.bottom - inset);
        if (auto brush = Linear(context, inner, stops, 3, {.1f, 0}, {.9f, 1})) context->DrawRoundedRectangle(Rounded(inner, radius - inset), brush.Get(), ring);
    }
    D2D1_RECT_F top = D2D1::RectF(box.left, box.top, box.right, box.top + std::min(h * .5f, radius * 2 + 30));
    if (auto glint = Radial(context, top, D2D1::ColorF(colour::kWhite, 54 / 255.f), .16f, .06f, .62f, .34f)) context->FillRectangle(top, glint.Get());
    D2D1_RECT_F lip = D2D1::RectF(box.left, box.top, box.right, box.top + std::min(h * .5f, 16.f));
    D2D1_GRADIENT_STOP fade[] = {{0.f, D2D1::ColorF(colour::kWhite, 48 / 255.f)}, {1.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)}};
    if (auto brush = Linear(context, lip, fade, 2, {0, 0}, {0, 1})) context->FillRectangle(lip, brush.Get());
    D2D1_RECT_F edge = D2D1::RectF(box.left + .6f, box.top + .6f, box.right - .6f, box.bottom - .6f);
    D2D1_GRADIENT_STOP rim[] = {{0.f, D2D1::ColorF(colour::kWhite, 170 / 255.f)}, {.22f, D2D1::ColorF(colour::kWhite, 95 / 255.f)}, {.55f, D2D1::ColorF(colour::kWhite, 22 / 255.f)},
                                {.85f, D2D1::ColorF(colour::kWhite, 44 / 255.f)}, {1.f, D2D1::ColorF(colour::kWhite, 110 / 255.f)}};
    if (auto brush = Linear(context, edge, rim, 5, {.05f, 0}, {.95f, 1})) context->DrawRoundedRectangle(Rounded(edge, radius - .6f), brush.Get(), 1.2f);
}

void optics::Pulse(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double seconds) {
    if (seconds <= 0 || seconds >= kPulseSeconds) return;
    D2D1_RECT_F bounds = D2D1::RectF(box.left + .55f, box.top + .55f, box.right - .55f, box.bottom - .55f);
    // Quick rise, slow settle: the swell peaks early and eases out with no overshoot.
    float eased = float(1 - std::exp(-7 * seconds / kPulseSeconds));
    float swell = std::sin(3.14159265f * std::min(1.f, eased * 1.15f));
    float centre = -.2f + 1.4f * eased, width = .16f;
    auto clamp = [](float v) { return std::clamp(v, 0.f, 1.f); };
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)},
                                  {clamp(centre - width), D2D1::ColorF(colour::kWhite, 0 / 255.f)},
                                  {clamp(centre), D2D1::ColorF(colour::kWhite, int(std::lround(210 * swell)) / 255.f)},
                                  {clamp(centre + width), D2D1::ColorF(colour::kWhite, 0 / 255.f)},
                                  {1.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)}};
    auto brush = Linear(context, bounds, stops, 5, {0, 0}, {1, 1});
    if (!brush) return;
    // Clipped to the glass, so only the inner half of the thickened stroke shows.
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1RoundedRectangleGeometry> clip;
    if (!factory || FAILED(factory->CreateRoundedRectangleGeometry(Rounded(bounds, radius), clip.Put()))) return;
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
    context->DrawRoundedRectangle(Rounded(bounds, radius), brush.Get(), 1.6f + 2.4f * swell);
    context->PopLayer();
}

void optics::Flare(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float across, double seconds) {
    if (seconds <= 0 || seconds >= kFlareSeconds) return;
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour::kWhite, 235 / 255.f)}, {.45f, D2D1::ColorF(colour::kTileLight, 120 / 255.f)}, {1.f, D2D1::ColorF(colour::kTileLight, 0 / 255.f)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, 3, collection.Put()))) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    if (FAILED(context->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(box.left + w * across, box.bottom), D2D1::Point2F(), w * .75f, h * 1.1f),
            collection.Get(), brush.Put())))
        return;
    double ms = seconds * 1000;
    brush->SetOpacity(float(std::min(1.0, ms / 90) * (1 - std::clamp((ms - 90) / (kFlareSeconds * 1000 - 90), 0.0, 1.0))));
    context->FillRoundedRectangle(Rounded(box, radius), brush.Get());
}

void optics::TileShadow(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    Com<ID2D1SolidColorBrush> shade;
    if (FAILED(context->CreateSolidColorBrush(D2D1::ColorF(colour::kTileShade, 5 / 255.f), shade.Put()))) return;
    for (int i = 5; i >= 1; --i) {
        D2D1_RECT_F r = D2D1::RectF(box.left + i * .35f, box.top + 2.5f + i * .12f, box.right - i * .35f, box.bottom + 1.5f + i * .12f);
        context->FillRoundedRectangle(Rounded(r, radius), shade.Get());
    }
}

void optics::Tile(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius) {
    float width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (width < 3 || height < 3) return;
    D2D1_RECT_F box = D2D1::RectF(rect.left + .65f, rect.top + .65f, rect.right - .65f, rect.bottom - .65f);
    Com<ID2D1Factory> factory;
    context->GetFactory(factory.Put());
    Com<ID2D1RoundedRectangleGeometry> clip;
    if (!factory || FAILED(factory->CreateRoundedRectangleGeometry(Rounded(box, radius), clip.Put()))) return;
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);

    D2D1_GRADIENT_STOP depth[] = {{0.f, D2D1::ColorF(colour::kBlack, 0 / 255.f)}, {.64f, D2D1::ColorF(colour::kBlack, 0 / 255.f)}, {1.f, D2D1::ColorF(colour::kLensShade, 27 / 255.f)}};
    if (auto brush = Linear(context, box, depth, 3, {0, 0}, {0, 1})) context->FillRectangle(box, brush.Get());
    D2D1_GRADIENT_STOP rim[] = {{0.f, D2D1::ColorF(colour::kWhite, 155 / 255.f)}, {.18f, D2D1::ColorF(colour::kKnobLight, 72 / 255.f)}, {.52f, D2D1::ColorF(colour::kKnobGlow, 12 / 255.f)}, {1.f, D2D1::ColorF(colour::kKnobEdge, 33 / 255.f)}};
    if (auto brush = Linear(context, box, rim, 4, {.18f, 0}, {.78f, 1})) context->DrawRoundedRectangle(Rounded(box, radius), brush.Get(), .85f);
    if (width > 24 && height > 24) {
        float h = box.bottom - box.top;
        D2D1_RECT_F top = D2D1::RectF(box.left, box.top, box.right, box.top + std::min(h * .42f, radius * 1.6f + 10));
        D2D1_GRADIENT_STOP sheen[] = {{0.f, D2D1::ColorF(colour::kWhite, 26 / 255.f)}, {1.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)}};
        if (auto brush = Linear(context, top, sheen, 2, {0, 0}, {0, 1})) context->FillRectangle(top, brush.Get());
        if (!style::Light()) LiquidEdge(context, box, radius);
    }
    context->PopLayer();

    // The resting reflection (it follows the pointer in C#, from .3, .12).
    D2D1_RECT_F inner = D2D1::RectF(rect.left + 1.5f, rect.top + 1.5f, rect.right - 1.5f, rect.bottom - 1.5f);
    if (auto glow = Radial(context, inner, D2D1::ColorF(colour::kWhite, 10 / 255.f), .3f, .12f, .75f, .8f)) context->FillRoundedRectangle(Rounded(inner, radius - 1.5f), glow.Get());
}

}  // namespace otb
