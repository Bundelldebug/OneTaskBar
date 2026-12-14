#pragma once
#include <d2d1_1.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace otb::m3e {

// Official Material 3 Expressive Shape Scale (https://m3.material.io/styles/shape)
namespace shape {
inline constexpr float kExtraSmall = 4.f;
inline constexpr float kSmall = 8.f;
inline constexpr float kMedium = 12.f;
inline constexpr float kLarge = 16.f;
inline constexpr float kLargeIncreased = 20.f;
inline constexpr float kExtraLarge = 28.f;
inline constexpr float kExtraLargeIncreased = 32.f;
inline constexpr float kExtraExtraLarge = 48.f;

inline float Morph(float resting, float active, float progress, float maxRadius) {
    float r = resting + (active - resting) * progress;
    return std::clamp(r, kExtraSmall, std::max(kExtraSmall, maxRadius));
}
}  // namespace shape

// Official Material 3 Expressive Motion Physics Spring Tokens (https://m3.material.io/styles/motion)
struct SpringToken {
    double damping;    // damping ratio (zeta)
    double stiffness;  // spring stiffness (k)
};

namespace motion {
// Spatial springs (position, size, layout, shape morph) — lively overshoot
inline constexpr SpringToken kFastSpatial{0.6, 800.0};
inline constexpr SpringToken kDefaultSpatial{0.8, 380.0};
inline constexpr SpringToken kSlowSpatial{0.8, 200.0};

// Effects springs (color, opacity, state layers) — critically damped, zero overshoot
inline constexpr SpringToken kFastEffects{1.0, 3800.0};
inline constexpr SpringToken kDefaultEffects{1.0, 1600.0};
inline constexpr SpringToken kSlowEffects{1.0, 800.0};

// Evaluates analytical unit-step response of a damped spring at elapsed `t` seconds.
inline double EvaluateSpring(double t, SpringToken spec) {
    if (t <= 0.0) return 0.0;
    const double wn = std::sqrt(spec.stiffness);
    const double z = spec.damping;
    if (z >= 0.999) {
        // Critically damped
        const double e = std::exp(-wn * t);
        return 1.0 - e * (1.0 + wn * t);
    }
    const double wd = wn * std::sqrt(1.0 - z * z);
    const double e = std::exp(-z * wn * t);
    return 1.0 - e * (std::cos(wd * t) + (z * wn / wd) * std::sin(wd * t));
}
}  // namespace motion

// Full Material 3 Expressive Tonal Color Roles (Light & Dark)
struct Scheme {
    bool dark = false;
    D2D1_COLOR_F surface{};
    D2D1_COLOR_F surfaceDim{};
    D2D1_COLOR_F surfaceBright{};
    D2D1_COLOR_F surfaceContainerLowest{};
    D2D1_COLOR_F surfaceContainerLow{};
    D2D1_COLOR_F surfaceContainer{};
    D2D1_COLOR_F surfaceContainerHigh{};
    D2D1_COLOR_F surfaceContainerHighest{};

    D2D1_COLOR_F primary{};
    D2D1_COLOR_F onPrimary{};
    D2D1_COLOR_F primaryContainer{};
    D2D1_COLOR_F onPrimaryContainer{};

    D2D1_COLOR_F secondary{};
    D2D1_COLOR_F onSecondary{};
    D2D1_COLOR_F secondaryContainer{};
    D2D1_COLOR_F onSecondaryContainer{};

    D2D1_COLOR_F tertiary{};
    D2D1_COLOR_F onTertiary{};
    D2D1_COLOR_F tertiaryContainer{};
    D2D1_COLOR_F onTertiaryContainer{};

    D2D1_COLOR_F onSurface{};
    D2D1_COLOR_F onSurfaceVariant{};
    D2D1_COLOR_F outline{};
    D2D1_COLOR_F outlineVariant{};
    D2D1_COLOR_F error{};
    D2D1_COLOR_F onError{};
};

// Reloads M3E seed color / dynamic wallpaper preference from settings.json.
void Reload(int seedPreset, UINT32 customRgb, bool dynamicWallpaper);

// Returns the active Material 3 Expressive color scheme for light or dark mode.
Scheme Current(bool dark);

// Active seed RGB (0xRRGGBB).
UINT32 ActiveSeed();

// Authentic Material 3 Expressive component painters
void DrawSurface(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float radius, const D2D1_COLOR_F& fill,
                 const D2D1_COLOR_F& outline, float outlineWidth = 1.f);
void DrawExpressiveSwitch(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float onProgress, bool pressed, bool dark);
void DrawExpressiveSlider(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float ratio, bool pressed, bool dark);
void DrawExpressiveChip(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, bool selected, float pressProgress, bool dark);
void DrawExpressiveTile(ID2D1DeviceContext* ctx, const D2D1_RECT_F& box, float activeProgress, bool dark);

}  // namespace otb::m3e
