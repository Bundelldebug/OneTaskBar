#include "ui/ArtworkPalette.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Com.h"
#include "core/RustCore.h"

namespace otb {

namespace {

struct Rgb {
    int r, g, b;
};

D2D1_COLOR_F Color(const Rgb& c) { return D2D1::ColorF(c.r / 255.f, c.g / 255.f, c.b / 255.f, 1); }
Rgb Shade(const Rgb& c, double factor) {
    return {int(std::lround(c.r * factor)), int(std::lround(c.g * factor)), int(std::lround(c.b * factor))};
}
// The tone as it shows at `opacity` over white (C# OnWhite, with its .955 factor).
Rgb OnWhite(const Rgb& c, int opacity) {
    double a = opacity / 255.0 * .955;
    return {int(std::lround(c.r * a + 255 * (1 - a))), int(std::lround(c.g * a + 255 * (1 - a))), int(std::lround(c.b * a + 255 * (1 - a)))};
}
double Channel(int c) {
    double x = c / 255.0;
    return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
}
double Luminance(const Rgb& c) { return .2126 * Channel(c.r) + .7152 * Channel(c.g) + .0722 * Channel(c.b); }
double Contrast(const Rgb& a, const Rgb& b) {
    double x = Luminance(a), y = Luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
Rgb ProgressTint(const Rgb& c) {
    int low = std::min({c.r, c.g, c.b}), high = std::max({c.r, c.g, c.b});
    if (high - low < 24) return {99, 83, 255};
    auto stretch = [&](int v) { return 32 + 223 * (v - low) / (high - low); };
    return {stretch(c.r), stretch(c.g), stretch(c.b)};
}

ArtworkPalette Make(const Rgb& dominant) {
    const Rgb text{244, 248, 245};
    Rgb tone = Shade(dominant, .45);
    for (int i = 0; i < 32 && Contrast(text, OnWhite(tone, 220)) < 5.4; ++i) tone = Shade(tone, .90);
    return {Color(dominant), Color(tone), Color(ProgressTint(dominant))};
}

}  // namespace

ArtworkPalette ArtworkPalette::Neutral() { return Make({104, 115, 110}); }

ArtworkPalette ArtworkPalette::SelectPaletteColor(auto& pixels) {
    OtbRgb dom{}, tone{}, prog{};
    if (!otb_palette_extract(pixels.data(), pixels.size() / 4, &dom, &tone, &prog)) {
        return Neutral();
    }
    return {Color({dom.r, dom.g, dom.b}), Color({tone.r, tone.g, tone.b}), Color({prog.r, prog.g, prog.b})};
}

ArtworkPalette ArtworkPalette::Read(IWICBitmapSource* cover) {
    if (!cover) return Neutral();
    UINT width = 0, height = 0;
    cover->GetSize(&width, &height);
    if (!width || !height) return Neutral();
    auto* wic = Graphics::Instance().Wic();
    double factor = std::min(1.0, 32.0 / std::max(width, height));
    UINT w = std::max(1u, UINT(width * factor)), h = std::max(1u, UINT(height * factor));
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    if (FAILED(wic->CreateBitmapScaler(scaler.Put())) || FAILED(scaler->Initialize(cover, w, h, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return Neutral();
    std::vector<BYTE> pixels(size_t(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()))) return Neutral();
    return SelectPaletteColor(pixels);
}

}  // namespace otb
