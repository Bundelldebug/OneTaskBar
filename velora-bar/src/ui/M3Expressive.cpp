#include "ui/M3Expressive.h"

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "ui/Fluid.h"

namespace otb::m3e {

namespace {

// Curated Material 3 Expressive seed presets (Vibrant / Expressive palettes)
// 0 = Dynamic Wallpaper, 1 = Expressive Indigo, 2 = Orchid Violet, 3 = Vibrant Teal, 4 = Terracotta Coral, 5 = Sage Emerald
constexpr UINT32 kSeeds[] = {
    0x6750A4,  // Dynamic fallback (Material baseline purple-indigo)
    0x4F46E5,  // Expressive Indigo
    0x8B5CF6,  // Orchid Violet
    0x00897B,  // Vibrant Teal
    0xE05A47,  // Terracotta Coral
    0x2E7D32,  // Sage Emerald
};

int g_seedPreset = 0;
UINT32 g_customRgb = 0x4F46E5;
bool g_dynamicWallpaper = true;

// HSL-to-RGB tonal palette generator tuned to Material 3 HCT lightness & chroma curves.
D2D1_COLOR_F Tone(double hueDeg, double sat, double tone01, float alpha = 1.f) {
    double h = std::fmod(hueDeg + 3600.0, 360.0);
    double s = std::clamp(sat, 0.0, 1.0);
    double l = std::clamp(tone01, 0.0, 1.0);
    double c = (1.0 - std::abs(2.0 * l - 1.0)) * s;
    double x = c * (1.0 - std::abs(std::fmod(h / 60.0, 2.0) - 1.0));
    double m = l - c * 0.5;
    double r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    return D2D1::ColorF(float(std::clamp(r + m, 0.0, 1.0)),
                        float(std::clamp(g + m, 0.0, 1.0)),
                        float(std::clamp(b + m, 0.0, 1.0)),
                        alpha);
}

void RgbToHsl(UINT32 rgb, double& hueDeg, double& sat) {
    double r = ((rgb >> 16) & 255) / 255.0;
    double g = ((rgb >> 8) & 255) / 255.0;
    double b = (rgb & 255) / 255.0;
    double hi = std::max({r, g, b}), lo = std::min({r, g, b});
    double d = hi - lo;
    double l = (hi + lo) * 0.5;
    if (d < 0.01) {
        hueDeg = 258.0;  // expressive indigo fallback for grey wallpapers
        sat = 0.68;
        return;
    }
    sat = d / (1.0 - std::abs(2.0 * l - 1.0));
    if (hi == r) hueDeg = 60.0 * std::fmod((g - b) / d + 6.0, 6.0);
    else if (hi == g) hueDeg = 60.0 * ((b - r) / d + 2.0);
    else hueDeg = 60.0 * ((r - g) / d + 4.0);
}

UINT32 ColorToRgb(D2D1_COLOR_F c) {
    UINT32 r = UINT32(std::clamp(int(std::lround(c.r * 255.f)), 0, 255));
    UINT32 g = UINT32(std::clamp(int(std::lround(c.g * 255.f)), 0, 255));
    UINT32 b = UINT32(std::clamp(int(std::lround(c.b * 255.f)), 0, 255));
    return (r << 16) | (g << 8) | b;
}

}  // namespace

void Reload(int seedPreset, UINT32 customRgb, bool dynamicWallpaper) {
    g_seedPreset = std::clamp(seedPreset, 0, 6);
    g_customRgb = customRgb & 0xFFFFFF;
    g_dynamicWallpaper = dynamicWallpaper || (g_seedPreset == 0);
}

UINT32 ActiveSeed() {
    if (g_seedPreset == 6) return g_customRgb;
    if (g_seedPreset >= 1 && g_seedPreset <= 5) return kSeeds[g_seedPreset];
    if (g_dynamicWallpaper) {
        UINT32 wp = ColorToRgb(fluid::WallpaperLight());
        if (wp != 0xE4EAF4 && wp != 0) return wp;
    }
    return kSeeds[1];
}

Scheme Current(bool dark) {
    double h = 258.0, s = 0.72;
    RgbToHsl(ActiveSeed(), h, s);
    // Expressive scheme pushes primary chroma vividly and rotates secondary (+24deg) & tertiary (+60deg)
    const double pSat = std::clamp(s * 0.85 + 0.25, 0.58, 0.92);
    const double secHue = std::fmod(h + 22.0, 360.0);
    const double terHue = std::fmod(h + 64.0, 360.0);
    const double nSat = 0.14;  // subtle tinted neutral surfaces (hallmark of M3 Expressive)

    Scheme sc;
    sc.dark = dark;
    if (dark) {
        sc.surface                 = Tone(h, nSat, 0.085);
        sc.surfaceDim              = Tone(h, nSat, 0.065);
        sc.surfaceBright           = Tone(h, nSat, 0.220);
        sc.surfaceContainerLowest  = Tone(h, nSat, 0.055);
        sc.surfaceContainerLow     = Tone(h, nSat, 0.115);
        sc.surfaceContainer        = Tone(h, nSat, 0.145);
        sc.surfaceContainerHigh    = Tone(h, nSat, 0.185);
        sc.surfaceContainerHighest = Tone(h, nSat, 0.230);

        sc.primary                 = Tone(h, pSat, 0.78);
        sc.onPrimary               = Tone(h, pSat, 0.16);
        sc.primaryContainer        = Tone(h, pSat * 0.85, 0.30);
        sc.onPrimaryContainer      = Tone(h, pSat, 0.92);

        sc.secondary               = Tone(secHue, 0.48, 0.76);
        sc.onSecondary             = Tone(secHue, 0.45, 0.18);
        sc.secondaryContainer      = Tone(secHue, 0.45, 0.28);
        sc.onSecondaryContainer    = Tone(secHue, 0.55, 0.90);

        sc.tertiary                = Tone(terHue, 0.72, 0.76);
        sc.onTertiary              = Tone(terHue, 0.65, 0.18);
        sc.tertiaryContainer       = Tone(terHue, 0.62, 0.30);
        sc.onTertiaryContainer     = Tone(terHue, 0.78, 0.92);

        sc.onSurface               = Tone(h, 0.08, 0.92);
        sc.onSurfaceVariant        = Tone(h, 0.12, 0.76);
        sc.outline                 = Tone(h, 0.14, 0.55);
        sc.outlineVariant          = Tone(h, 0.16, 0.30);
        sc.error                   = D2D1::ColorF(0xFFB4AB);
        sc.onError                 = D2D1::ColorF(0x690005);
    } else {
        sc.surface                 = Tone(h, nSat, 0.975);
        sc.surfaceDim              = Tone(h, nSat, 0.880);
        sc.surfaceBright           = Tone(h, nSat, 0.990);
        sc.surfaceContainerLowest  = D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
        sc.surfaceContainerLow     = Tone(h, nSat * 1.1, 0.955);
        sc.surfaceContainer        = Tone(h, nSat * 1.25, 0.935);
        sc.surfaceContainerHigh    = Tone(h, nSat * 1.35, 0.910);
        sc.surfaceContainerHighest = Tone(h, nSat * 1.45, 0.880);

        sc.primary                 = Tone(h, pSat, 0.43);
        sc.onPrimary               = D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
        sc.primaryContainer        = Tone(h, pSat * 0.90, 0.88);
        sc.onPrimaryContainer      = Tone(h, pSat, 0.15);

        sc.secondary               = Tone(secHue, 0.46, 0.44);
        sc.onSecondary             = D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
        sc.secondaryContainer      = Tone(secHue, 0.56, 0.88);
        sc.onSecondaryContainer    = Tone(secHue, 0.52, 0.16);

        sc.tertiary                = Tone(terHue, 0.68, 0.44);
        sc.onTertiary              = D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
        sc.tertiaryContainer       = Tone(terHue, 0.78, 0.88);
        sc.onTertiaryContainer     = Tone(terHue, 0.68, 0.16);

        sc.onSurface               = Tone(h, 0.12, 0.12);
        sc.onSurfaceVariant        = Tone(h, 0.14, 0.34);
        sc.outline                 = Tone(h, 0.14, 0.48);
        sc.outlineVariant          = Tone(h, 0.18, 0.78);
        sc.error                   = D2D1::ColorF(0xBA1A1A);
        sc.onError                 = D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
    }
    return sc;
}

void DrawSurface(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float radius, const D2D1_COLOR_F& fill,
                 const D2D1_COLOR_F& outline, float outlineWidth) {
    if (!ctx) return;
    float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * 0.5f);
    Com<ID2D1SolidColorBrush> brush;
    ctx->CreateSolidColorBrush(fill, brush.Put());
    if (brush) ctx->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), brush.Get());
    if (outlineWidth > 0.f && outline.a > 0.01f) {
        Com<ID2D1SolidColorBrush> stroke;
        ctx->CreateSolidColorBrush(outline, stroke.Put());
        float half = outlineWidth * 0.5f;
        D2D1_RECT_F in = D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half);
        if (stroke) ctx->DrawRoundedRectangle(D2D1::RoundedRect(in, std::max(0.f, r - half), std::max(0.f, r - half)), stroke.Get(), outlineWidth);
    }
}

void DrawExpressiveSwitch(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float onProgress, bool pressed, bool dark) {
    if (!ctx) return;
    const Scheme sc = Current(dark);
    const float t = std::clamp(onProgress, 0.f, 1.f);
    const float h = box.bottom - box.top;
    const float r = h * 0.5f;

    auto lerpColor = [](D2D1_COLOR_F a, D2D1_COLOR_F b, float k) {
        return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
    };

    // Track: surfaceContainerHighest + 2px outline when OFF -> primary solid when ON
    D2D1_COLOR_F trackFill = lerpColor(sc.surfaceContainerHighest, sc.primary, t);
    D2D1_COLOR_F trackStroke = sc.outline;
    trackStroke.a *= (1.f - t);
    DrawSurface(ctx, box, r, trackFill, trackStroke, 1.8f);

    // M3 Expressive Thumb: grows from 16dp (off) -> 24dp (on), 26dp when pressed
    const float baseThumb = h * (0.52f + 0.24f * t) + (pressed ? 2.5f : 0.f);
    const float thumbR = std::min(h * 0.44f, baseThumb * 0.5f);
    const float travelLeft = box.left + r;
    const float travelRight = box.right - r;
    const float cx = travelLeft + (travelRight - travelLeft) * t;
    const float cy = (box.top + box.bottom) * 0.5f;

    D2D1_COLOR_F thumbColor = lerpColor(sc.outline, sc.onPrimary, t);
    Com<ID2D1SolidColorBrush> brush;
    ctx->CreateSolidColorBrush(thumbColor, brush.Put());
    if (brush) ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), thumbR, thumbR), brush.Get());

    // Expressive checkmark inside thumb when ON
    if (t > 0.45f) {
        D2D1_COLOR_F iconCol = sc.primary;
        iconCol.a = std::clamp((t - 0.45f) / 0.55f, 0.f, 1.f);
        Com<ID2D1SolidColorBrush> check;
        ctx->CreateSolidColorBrush(iconCol, check.Put());
        if (check) {
            const float s = thumbR * 0.52f;
            ctx->DrawLine(D2D1::Point2F(cx - s * 0.85f, cy + s * 0.05f),
                          D2D1::Point2F(cx - s * 0.15f, cy + s * 0.72f), check.Get(), 1.9f);
            ctx->DrawLine(D2D1::Point2F(cx - s * 0.15f, cy + s * 0.72f),
                          D2D1::Point2F(cx + s * 0.90f, cy - s * 0.62f), check.Get(), 1.9f);
        }
    }
}

void DrawExpressiveSlider(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float ratio, bool pressed, bool dark) {
    if (!ctx) return;
    const Scheme sc = Current(dark);
    const float v = std::clamp(ratio, 0.f, 1.f);
    const float w = box.right - box.left;
    const float cy = (box.top + box.bottom) * 0.5f;
    const float trackH = 14.f;
    const float trackR = trackH * 0.5f;
    const float handleW = pressed ? 3.f : 4.5f;
    const float handleH = pressed ? 28.f : 24.f;
    const float gap = 5.f;
    const float hx = box.left + 8.f + (w - 16.f) * v;

    Com<ID2D1SolidColorBrush> brush;
    ctx->CreateSolidColorBrush(sc.primary, brush.Put());
    if (!brush) return;

    // Active track (pill left, rounded right before handle gap)
    float activeRight = hx - handleW * 0.5f - gap;
    if (activeRight > box.left + 4.f) {
        brush->SetColor(sc.primary);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left, cy - trackH * 0.5f, activeRight, cy + trackH * 0.5f), trackR, trackR), brush.Get());
    }
    // Inactive track (after handle gap, with M3E end stop dot)
    float inactiveLeft = hx + handleW * 0.5f + gap;
    if (inactiveLeft < box.right - 4.f) {
        brush->SetColor(sc.secondaryContainer);
        ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(inactiveLeft, cy - trackH * 0.5f, box.right, cy + trackH * 0.5f), trackR, trackR), brush.Get());
        brush->SetColor(sc.primary);
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(box.right - 6.f, cy), 2.2f, 2.2f), brush.Get());
    }
    // Vertical expressive pill handle
    brush->SetColor(sc.primary);
    ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hx - handleW * 0.5f, cy - handleH * 0.5f, hx + handleW * 0.5f, cy + handleH * 0.5f),
                                                handleW * 0.5f, handleW * 0.5f),
                              brush.Get());
}

void DrawExpressiveChip(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, bool selected, float pressProgress, bool dark) {
    if (!ctx) return;
    const Scheme sc = Current(dark);
    const float h = box.bottom - box.top;
    // Expressive shape morph: pill when resting/unselected -> 12dp rounded squircle when selected or pressed!
    const float morphT = selected ? 1.f : std::clamp(pressProgress, 0.f, 1.f);
    const float r = shape::Morph(h * 0.5f, shape::kMedium, morphT, h * 0.5f);
    D2D1_COLOR_F fill = selected ? sc.secondaryContainer : sc.surfaceContainerHigh;
    D2D1_COLOR_F stroke = selected ? D2D1::ColorF(0, 0, 0, 0) : sc.outlineVariant;
    DrawSurface(ctx, box, r, fill, stroke, selected ? 0.f : 1.f);
}

void DrawExpressiveTile(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float activeProgress, bool dark) {
    if (!ctx) return;
    const Scheme sc = Current(dark);
    const float t = std::clamp(activeProgress, 0.f, 1.f);
    const float maxR = std::min(box.right - box.left, box.bottom - box.top) * 0.5f;
    // M3E Quick Settings tile morph: full pill when OFF -> expressive 16dp rounded container when ON!
    const float r = shape::Morph(maxR, shape::kLarge, t, maxR);
    auto lerpColor = [](D2D1_COLOR_F a, D2D1_COLOR_F b, float k) {
        return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
    };
    D2D1_COLOR_F fill = lerpColor(sc.surfaceContainerHigh, sc.primaryContainer, t);
    D2D1_COLOR_F outline = sc.outlineVariant;
    outline.a *= (1.f - t) * 0.7f;
    DrawSurface(ctx, box, r, fill, outline, 1.f);
}

}  // namespace otb::m3e
