#include "ui/Refraction.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/Json.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/Style.h"

namespace otb {

namespace {

// Prism "menu" preset, in dp.
constexpr double kRefraction = 17, kEdge = 26, kOuterWidth = 7, kOuterRefraction = 12, kRimStrength = .4, kVibrance = 1.35;
constexpr double kLightX = -.45, kLightY = -.89;

double Clamp(double value, double low, double high) { return value < low ? low : value > high ? high : value; }

double Smooth(double a, double b, double x) {
    double t = Clamp((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

// 1 at the very edge, falling to 0 at depth >= width.
double Bevel(double depth, double width) {
    if (width <= 0) return 0;
    double v = 1 - Clamp(depth / width, 0, 1);
    return 1 - std::sqrt(std::max(0.0, 1 - v * v));
}

// Signed distance to a rounded rectangle centred on the origin (negative inside) and its outward normal.
double Distance(double x, double y, double halfWidth, double halfHeight, double radius, double& nx, double& ny) {
    double qx = std::fabs(x) - (halfWidth - radius), qy = std::fabs(y) - (halfHeight - radius);
    double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), outer = std::sqrt(ox * ox + oy * oy);
    double sx = x < 0 ? -1 : 1, sy = y < 0 ? -1 : 1;
    if (outer > 1e-6) {
        nx = sx * ox / outer;
        ny = sy * oy / outer;
    } else if (qx > qy) {
        nx = sx;
        ny = 0;
    } else {
        nx = 0;
        ny = sy;
    }
    return outer + std::min(std::max(qx, qy), 0.0) - radius;
}

void Box(const std::vector<uint32_t>& from, std::vector<uint32_t>& to, int width, int height, int radius, bool horizontal) {
    int length = horizontal ? width : height, lines = horizontal ? height : width, span = radius * 2 + 1;
    int stride = horizontal ? 1 : width;
    for (int line = 0; line < lines; ++line) {
        const uint32_t* in = from.data() + (horizontal ? size_t(line) * width : size_t(line));
        uint32_t* out = to.data() + (in - from.data());
        int r = 0, g = 0, b = 0;
        for (int k = -radius; k <= radius; ++k) {
            uint32_t p = in[size_t(std::clamp(k, 0, length - 1)) * stride];
            r += (p >> 16) & 255;
            g += (p >> 8) & 255;
            b += p & 255;
        }
        for (int i = 0; i < length; ++i) {
            out[size_t(i) * stride] = uint32_t(((r / span) << 16) | ((g / span) << 8) | (b / span));
            uint32_t add = in[size_t(std::min(length - 1, i + radius + 1)) * stride], drop = in[size_t(std::max(0, i - radius)) * stride];
            r += int((add >> 16) & 255) - int((drop >> 16) & 255);
            g += int((add >> 8) & 255) - int((drop >> 8) & 255);
            b += int(add & 255) - int(drop & 255);
        }
    }
}

// The screen in `area` (screen pixels), top-down BGRX.
bool Read(const RECT& area, std::vector<uint32_t>& pixels) {
    int width = area.right - area.left, height = area.bottom - area.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool read = false;
    if (bitmap && bits) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        read = BitBlt(memory, 0, 0, width, height, screen, area.left, area.top, SRCCOPY | CAPTUREBLT) != FALSE;
        GdiFlush();
        if (read) pixels.assign(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(width) * height);
        SelectObject(memory, old);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return read;
}

}  // namespace

bool refraction::Enabled() {
    float blur = 0, saturation = 1;
    if (!style::Glass95() || style::Light() || !style::LiquidBackdrop(false, blur, saturation)) return false;
    return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["LiquidRefraction"].Bool(false);
}

namespace refraction {
static bool SampleRim(bool& rim, int& width, int& height, double& edge, int& y, int& x) {
    // The rim leaves the middle empty: nothing to work out there.
    if (rim && x > edge && x < width - edge && y > edge && y < height - edge) {
        x = int(std::ceil(width - edge)) - 1;
        return true;
    }
    return false;
}

static void ApplyVibrance(double& tintR, double& tintA, double& red, double& green, double& blue) {
    double luma = .2126 * red + .7152 * green + .0722 * blue;
    red = luma + (red - luma) * kVibrance;
    green = luma + (green - luma) * kVibrance;
    blue = luma + (blue - luma) * kVibrance;
    red += (tintR - red) * tintA;
}

static void BlendPixelWeights(int& areaWidth, auto& second, int& y0, int& y1, int& x0, int& x1, double& tx, double& ty, double& red,
    double& green, double& blue) {
    for (int k = 0; k < 4; ++k) {
        uint32_t p = second[size_t(k < 2 ? y0 : y1) * areaWidth + ((k & 1) == 0 ? x0 : x1)];
        double weight = ((k & 1) == 0 ? 1 - tx : tx) * (k < 2 ? 1 - ty : ty);
        red += ((p >> 16) & 255) * weight;
        green += ((p >> 8) & 255) * weight;
        blue += (p & 255) * weight;
    }
}

static void ApplyPixelCoverage(int& width, auto& output, int& y, int& x, double& coverage, double& blue, double& green, double& red,
    double& darken, double& glow) {
    uint8_t* o = output.data() + (size_t(y) * width + x) * 4;
    o[0] = uint8_t(Clamp(blue * darken + glow, 0, 255) * coverage);
    o[1] = uint8_t(Clamp(green * darken + glow, 0, 255) * coverage);
    o[2] = uint8_t(Clamp(red * darken + glow, 0, 255) * coverage);
    o[3] = uint8_t(std::lround(coverage * 255));
}
}  // namespace refraction

namespace refraction {
static Com<IWICBitmap> RenderRefractionDepth(const RECT& surface, float& radius, float& scale, bool& dark, bool& rim, auto& result,
    int& width, int& height, RECT& area, int& areaWidth, int& areaHeight, auto& second) {
    std::vector<uint8_t> output(size_t(width) * height * 4, 0);
    double halfWidth = width / 2.0, halfHeight = height / 2.0, bendEdge = kRefraction * scale, edge = kEdge * scale, outerW = kOuterWidth * scale,
           outerR = kOuterRefraction * scale, corner = std::min<double>(radius, std::min(halfWidth, halfHeight));
    double tintR = dark ? 28 : 250, tintG = dark ? 28 : 250, tintB = dark ? 30 : 252, tintA = rim ? (dark ? .62 : .5) : .5;
    double edgeDark = dark ? .32 * .4 : .32;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (SampleRim(rim, width, height, edge, y, x)) continue;
            double px = x + .5 - halfWidth, py = y + .5 - halfHeight, nx, ny;
            double d = Distance(px, py, halfWidth, halfHeight, corner, nx, ny);
            double coverage = Clamp(.5 - d, 0, 1);
            if (coverage <= 0) continue;
            double depth = std::max(-d, 0.0), lip = 1 - Smooth(0, outerW, depth);
            double fade = rim ? 1 - Smooth(edge * .12, edge * .62, depth) : 1;
            if (fade <= 0) continue;
            coverage *= fade;
            double bend = bendEdge * Bevel(depth, edge) + outerR * Bevel(depth, outerW) * lip;
            double sx = surface.left + x + .5 + nx * bend - area.left, sy = surface.top + y + .5 + ny * bend - area.top;
            double fx = Clamp(sx - .5, 0, areaWidth - 1), fy = Clamp(sy - .5, 0, areaHeight - 1);
            int x0 = int(fx), y0 = int(fy), x1 = std::min(areaWidth - 1, x0 + 1), y1 = std::min(areaHeight - 1, y0 + 1);
            double tx = fx - x0, ty = fy - y0, r = 0, g = 0, b = 0;
            BlendPixelWeights(areaWidth, second, y0, y1, x0, x1, tx, ty, r, g, b);
            ApplyVibrance(tintR, tintA, r, g, b);
            g += (tintG - g) * tintA;
            b += (tintB - b) * tintA;
            double shine = std::max(0.0, nx * kLightX + ny * kLightY), line = 1 - Smooth(0, 1.4 * scale, depth), mask = 1 - Smooth(0, 2.2 * scale, depth);
            double darken = 1 - edgeDark * line * (1 - shine);
            double glow = kRimStrength * mask * (.25 + .75 * shine) * 255;
            ApplyPixelCoverage(width, output, y, x, coverage, b, g, r, darken, glow);
        }
    }
    Graphics::Instance().Wic()->CreateBitmapFromMemory(UINT(width), UINT(height), GUID_WICPixelFormat32bppPBGRA, UINT(width) * 4, UINT(output.size()), output.data(),
                                                       result.Put());
    return result;
}
}  // namespace refraction

Com<IWICBitmap> refraction::Still(const RECT& surface, float radius, float scale, bool dark, bool rim) {
    Com<IWICBitmap> result;
    int w = surface.right - surface.left, h = surface.bottom - surface.top;
    if (w < 40 || h < 40 || int64_t(w) * h > 1500000) return result;
    int margin = int(std::ceil((kRefraction + kOuterRefraction + 2) * scale));
    RECT virtualScreen{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    virtualScreen.right = virtualScreen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualScreen.bottom = virtualScreen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    RECT wanted{surface.left - margin, surface.top - margin, surface.right + margin, surface.bottom + margin}, area{};
    if (!IntersectRect(&area, &wanted, &virtualScreen)) return result;
    int aw = area.right - area.left, ah = area.bottom - area.top;
    std::vector<uint32_t> screen;
    if (!Read(area, screen)) return result;
    // Two box-blur passes per axis approximate a soft Gaussian (Prism's high level blur, 2 dp).
    int soft = std::max(1, int(std::lround(2 * scale)));
    std::vector<uint32_t> first(screen.size()), second(screen.size());
    Box(screen, first, aw, ah, soft, true);
    Box(first, second, aw, ah, soft, false);
    Box(second, first, aw, ah, soft, true);
    Box(first, second, aw, ah, soft, false);

    return RenderRefractionDepth(surface, radius, scale, dark, rim, result, w, h, area, aw, ah, second);
}

void refraction::Draw(ID2D1DeviceContext* context, IWICBitmap* still, const D2D1_RECT_F& box) {
    if (!still) return;
    Com<ID2D1Bitmap> bitmap;
    if (FAILED(context->CreateBitmapFromWicBitmap(still, nullptr, reinterpret_cast<ID2D1Bitmap1**>(bitmap.Put())))) return;
    context->DrawBitmap(bitmap.Get(), box, 1, D2D1_INTERPOLATION_MODE_LINEAR);
}

}  // namespace otb
