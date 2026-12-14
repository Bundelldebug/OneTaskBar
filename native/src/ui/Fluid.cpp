#include "ui/Fluid.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/Json.h"
#include "desktop/Wallpaper.h"
#include "gfx/Graphics.h"

namespace otb {

namespace {

// Fluid.GlowNone / GlowCustom / GlowAuto and the preset colours.
constexpr int kNone = 5, kCustom = 6, kAuto = 7;
constexpr UINT32 kPresets[] = {0xF46A2E, 0xFF5C9E, 0x9A6BFF, 0x3D9BFF, 0x3DD68C};
constexpr UINT32 kFallback = 0xF46A2E, kSilver = 0xE4EAF4;

UINT32 colour = kFallback;
bool on = true, automatic = false;
UINT32 wallpaperColour = kFallback;
ULONGLONG wallpaperAt = 0;

UINT32 Pack(double r, double g, double b) {
    return (UINT32(std::lround(r * 255)) << 16) | (UINT32(std::lround(g * 255)) << 8) | UINT32(std::lround(b * 255));
}

double Hue(double r, double g, double b, double max, double delta) {
    if (max == r) return std::fmod((g - b) / delta + 6, 6.0);
    if (max == g) return (b - r) / delta + 2;
    return (r - g) / delta + 4;
}

// FluidAutoGlow.FromBackground / Lift: the hue kept, vivid and bright enough to glow; a colourless picture glows silver.
UINT32 FromBackground(double r, double g, double b) {
    double max = std::max({r, g, b}), min = std::min({r, g, b}), delta = max - min;
    if (delta < .08) return kSilver;
    double hue = Hue(r, g, b, max, delta) * 60, saturation = std::clamp(delta / max, .55, 1.0), value = std::max(.92, max);
    double c = value * saturation, x = c * (1 - std::abs(std::fmod(hue / 60, 2.0) - 1)), m = value - c;
    double rr = 0, gg = 0, bb = 0;
    if (hue < 60) rr = c, gg = x;
    else if (hue < 120) rr = x, gg = c;
    else if (hue < 180) gg = c, bb = x;
    else if (hue < 240) gg = x, bb = c;
    else if (hue < 300) rr = x, bb = c;
    else rr = c, bb = x;
    return Pack(rr + m, gg + m, bb + m);
}

static UINT32 WeighColorBuckets(auto& pixels) {
    constexpr int kBuckets = 36;
    double weight[kBuckets]{}, red[kBuckets]{}, green[kBuckets]{}, blue[kBuckets]{};
    int counted = 0;
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        if (pixels[i + 3] < 128) continue;
        ++counted;
        double b = pixels[i] / 255.0, g = pixels[i + 1] / 255.0, r = pixels[i + 2] / 255.0;
        double max = std::max({r, g, b}), delta = max - std::min({r, g, b});
        if (max < .12 || delta < .06 || delta / max < .1) continue;
        int bucket = std::min(kBuckets - 1, int(Hue(r, g, b, max, delta) * 60 / 10));
        double amount = delta / max * std::sqrt(max);
        weight[bucket] += amount;
        red[bucket] += r * amount;
        green[bucket] += g * amount;
        blue[bucket] += b * amount;
    }
    if (!counted) return kFallback;
    int best = 0;
    double most = -1;
    for (int n = 0; n < kBuckets; ++n) {
        double sum = weight[n] + weight[(n + 1) % kBuckets] + weight[(n + kBuckets - 1) % kBuckets];
        if (sum > most) most = sum, best = n;
    }
    if (most < counted * .015) return kSilver;
    double r = 0, g = 0, b = 0, total = 0;
    for (int d = -1; d <= 1; ++d) {
        int n = (best + d + kBuckets) % kBuckets;
        r += red[n], g += green[n], b += blue[n], total += weight[n];
    }
    if (total <= 0) return kSilver;
    return FromBackground(r / total, g / total, b / total);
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

// The picture is looked at again at most every five minutes: reading it decodes the whole wallpaper.
UINT32 FromWallpaper() {
    ULONGLONG now = GetTickCount64();
    if (wallpaperAt && now - wallpaperAt < 300000) return wallpaperColour;
    wallpaperAt = now;
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    Wallpaper wallpaper = Wallpaper::Read(info.rcMonitor);
    // Not readable yet (asked before COM was ready): try again next time rather than glow silver for five minutes.
    if (!wallpaper.picture) {
        wallpaperAt = 0;
        return wallpaperColour;
    }
    wallpaperColour = Extract(wallpaper.picture.Get());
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
        colour = FromWallpaper();
        return;
    }
    if (choice == kCustom) {
        // "#AARRGGBB" or "#RRGGBB".
        std::wstring text = settings["FluidGlowColor"].String();
        colour = text.size() >= 7 && text[0] == L'#' ? UINT32(wcstoul(text.c_str() + text.size() - 6, nullptr, 16)) : kFallback;
    } else {
        colour = kPresets[choice < 5 ? choice : 0];
    }
}

D2D1_COLOR_F fluid::Tint(D2D1_COLOR_F c) {
    const UINT32 chosen = automatic ? FromWallpaper() : colour;
    const double gr = ((chosen >> 16) & 255) / 255.0, gg = ((chosen >> 8) & 255) / 255.0, gb = (chosen & 255) / 255.0;
    const double top = std::max({gr, gg, gb}), span = top - std::min({gr, gg, gb});
    // The Red Dot Fluid AI tangerine anchor, 0xF46A2E: hue 18.2 degrees, saturation .81.
    const double turn = span > .02 ? Hue(gr, gg, gb, top, span) * 60 - 18.2 : 0;
    const double scale = !on || span <= .02 ? 0 : std::min(1.15, span / top / .81);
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

D2D1_COLOR_F fluid::Glow(int alpha) { return D2D1::ColorF(automatic ? FromWallpaper() : colour, on ? alpha / 255.f : 0.f); }

D2D1_COLOR_F fluid::Pale(int alpha) {
    D2D1_COLOR_F c = Glow(alpha);
    c.r += (1 - c.r) * .45f;
    c.g += (1 - c.g) * .45f;
    c.b += (1 - c.b) * .45f;
    return c;
}

}  // namespace otb
