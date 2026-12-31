#include "ui/Fluid.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/Json.h"
#include "core/RustCore.h"
#include "desktop/Wallpaper.h"
#include "gfx/Graphics.h"

namespace otb {

namespace {

// Fluid.GlowNone / GlowCustom / GlowAuto and the preset colours.
constexpr int kNone = 5, kCustom = 6, kAuto = 7;
constexpr UINT32 kFallback = colour::kGlowOrange, kSilver = colour::kGlowSilver;

UINT32 glow = kFallback;
bool on = true, automatic = false;
constexpr ULONGLONG kWallpaperRefreshMs = 300000, kWallpaperRetryMs = 5000;
UINT32 wallpaperColour = kFallback;
ULONGLONG wallpaperUntil = 0;

double Hue(double r, double g, double b, double max, double delta) {
    if (max == r) return std::fmod((g - b) / delta + 6, 6.0);
    if (max == g) return (b - r) / delta + 2;
    return (r - g) / delta + 4;
}

static UINT32 WeighColorBuckets(auto& pixels) {
    return otb_fluid_glow_extract(pixels.data(), pixels.size() / 4);
}

// FluidAutoGlow.Extract: the strongest hue (with its neighbours) of a 96 wide copy, weighted by vividness.
UINT32 Extract(IWICBitmapSource* picture) {
    UINT w = 0, h = 0;
    if (!picture || FAILED(picture->GetSize(&w, &h)) || !w || !h) return kFallback;
    UINT width = 96, height = std::max(1u, UINT(96.0 * h / w));
    Com<IWICBitmapScaler> scaler;
    if (FAILED(Graphics::Instance().Wic()->CreateBitmapScaler(scaler.Put())) ||
        FAILED(scaler->Initialize(picture, width, height, WICBitmapInterpolationModeFant)))
        return kFallback;
    std::vector<BYTE> pixels(size_t(width) * height * 4);
    if (FAILED(scaler->CopyPixels(nullptr, width * 4, UINT(pixels.size()), pixels.data()))) return kFallback;
    return WeighColorBuckets(pixels);
}

// The picture is looked at again at most every five minutes (or five seconds after a read failure).
UINT32 FromWallpaper() {
    ULONGLONG now = GetTickCount64();
    if (wallpaperUntil && now < wallpaperUntil) return wallpaperColour;
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    Wallpaper wallpaper = Wallpaper::Read(info.rcMonitor);
    // Not readable yet (asked before COM was ready): back off briefly instead of retrying every paint call.
    if (!wallpaper.picture) {
        wallpaperUntil = now + kWallpaperRetryMs;
        return wallpaperColour;
    }
    wallpaperColour = Extract(wallpaper.picture.Get());
    wallpaperUntil = now + kWallpaperRefreshMs;
    return wallpaperColour;
}

}  // namespace

bool iconColours = true;

bool fluid::IconGlows() { return iconColours; }

void fluid::Reload(const Json& settings) {
    int choice = int(settings["FluidGlow"].Number(0));
    if (choice < 0 || choice > kAuto) choice = 0;
    on = choice != kNone;
    iconColours = on && settings["FluidIconGlow"].Bool(true);
    automatic = choice == kAuto;
    if (choice == kAuto) {
        glow = FromWallpaper();
        return;
    }
    if (choice == kCustom) {
        // "#AARRGGBB" or "#RRGGBB".
        std::wstring text = settings["FluidGlowColor"].String();
        glow = text.size() >= 7 && text[0] == L'#' ? UINT32(wcstoul(text.c_str() + text.size() - 6, nullptr, 16)) : kFallback;
    } else {
        glow = colour::kGlowPresets[choice < 5 ? choice : 0];
    }
}

D2D1_COLOR_F fluid::Tint(D2D1_COLOR_F c) {
    const UINT32 chosen = automatic ? FromWallpaper() : glow;
    const double gr = ((chosen >> 16) & 255) / 255.0, gg = ((chosen >> 8) & 255) / 255.0, gb = (chosen & 255) / 255.0;
    const double top = std::max({gr, gg, gb}), span = top - std::min({gr, gg, gb});
    // The design's own glow, 0xFF8A3D: hue 23.8 degrees, saturation .76.
    const double turn = span > .02 ? Hue(gr, gg, gb, top, span) * 60 - 23.8 : 0;
    const double scale = !on || span <= .02 ? 0 : std::min(1.15, span / top / .76);
    const double max = std::max({c.r, c.g, c.b}), delta = max - std::min({c.r, c.g, c.b});
    if (delta < .004) return c;  // whites and greys stay
    double hue = std::fmod(Hue(c.r, c.g, c.b, max, delta) * 60 + turn + 720, 360.0);
    const double chroma = std::min(max, delta * scale), x = chroma * (1 - std::abs(std::fmod(hue / 60, 2.0) - 1)), m = max - chroma;
    double r = 0, g = 0, b = 0;
    if (hue < 60) r = chroma, g = x;
    else if (hue < 120) r = x, g = chroma;
    else if (hue < 180) g = chroma, b = x;
    else if (hue < 240) g = x, b = chroma;
    else if (hue < 300) r = x, b = chroma;
    else r = chroma, b = x;
    return D2D1::ColorF(float(r + m), float(g + m), float(b + m), c.a);
}

D2D1_COLOR_F fluid::WallpaperLight() { return D2D1::ColorF(FromWallpaper()); }

D2D1_COLOR_F fluid::Glow(int alpha) { return D2D1::ColorF(automatic ? FromWallpaper() : glow, on ? alpha / 255.f : 0.f); }

D2D1_COLOR_F fluid::Pale(int alpha) {
    D2D1_COLOR_F c = Glow(alpha);
    c.r += (1 - c.r) * .45f;
    c.g += (1 - c.g) * .45f;
    c.b += (1 - c.b) * .45f;
    return c;
}

}  // namespace otb
