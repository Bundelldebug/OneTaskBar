#include "ui/TrayArtwork.h"
#include <algorithm>

namespace otb::tray_art {
bool Neutral(const TrayIconImage& image) {
    unsigned colored = 0, light = 0, dark = 0;
    for (uint32_t pixel : image.pixels) {
        unsigned alpha = pixel >> 24;
        if (alpha < 96)
            continue;
        int r = pixel >> 16 & 255, g = pixel >> 8 & 255, b = pixel & 255;
        colored += std::max({r, g, b}) - std::min({r, g, b}) > 36;
        if (colored >= 3)
            return false;
        // its brightness (unpremultiplied) — an icon of light and dark parts (Discord's face with its
        // eyes) is drawn as it is: painting it one colour filled the eyes in.
        if (alpha >= 200) {
            int level = std::max({r, g, b}) * 255 / int(alpha);
            light += level >= 170;
            dark += level <= 80;
        }
    }
    return !(light >= 4 && dark >= 4);
}
Com<ID2D1Bitmap> Bitmap(ID2D1DeviceContext* context, const TrayIconImage& image, D2D1_COLOR_F ink) {
    Com<ID2D1Bitmap> bitmap;
    if (!image.width || !image.height)
        return bitmap;
    std::vector<uint32_t> tinted;
    const uint32_t* pixels = image.pixels.data();
    if (Neutral(image)) {
        tinted.reserve(image.pixels.size());
        for (uint32_t pixel : image.pixels) {
            unsigned alpha = pixel >> 24;
            tinted.push_back(alpha << 24 | unsigned(ink.r * alpha) << 16 | unsigned(ink.g * alpha) << 8 | unsigned(ink.b * alpha));
        }
        pixels = tinted.data();
    }
    context->CreateBitmap(D2D1::SizeU(image.width, image.height), pixels, image.width * 4,
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), bitmap.Put());
    return bitmap;
}
}
