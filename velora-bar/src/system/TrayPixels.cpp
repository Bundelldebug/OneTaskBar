#include "system/TrayPixels.h"
#include <algorithm>
#include <cstdlib>
#include "core/RustCore.h"

namespace otb::tray_detail {
Frame::~Frame() { Clear(); }
void Frame::Clear() {
    if (dc && previous)
        SelectObject(dc, previous);
    if (bitmap)
        DeleteObject(bitmap);
    if (dc)
        DeleteDC(dc);
    dc = nullptr;
    bitmap = nullptr;
    previous = nullptr;
    bits = nullptr;
    width = height = 0;
}
bool Frame::Read(HWND window) {
    RECT next{};
    if (!window || !GetWindowRect(window, &next))
        return false;
    // PrintWindow is synchronous. Skip a blocked shell before lending it our drawing context.
    if (!SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 120, nullptr))
        return false;
    int w = next.right - next.left, h = next.bottom - next.top;
    if (w < 1 || h < 1 || w > 16384 || h > 16384 || size_t(w) * h > 16 * 1024 * 1024)
        return false;
    if (w != width || h != height || !bitmap) {
        Clear();
        dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap) {
            Clear();
            return false;
        }
        previous = SelectObject(dc, bitmap);
        width = w;
        height = h;
    }
    bounds = next;
    if (!PrintWindow(window, dc, 2 /* PW_RENDERFULLCONTENT */))
        return false;
    GdiFlush();
    return true;
}
uint64_t Frame::Hash(const RECT& button) const {
    int w = button.right - button.left, h = button.bottom - button.top;
    int side = int(std::min(w, h) * .82);
    int l = button.left - bounds.left + int((w - side) / 2.0 + .5);
    int t = button.top - bounds.top + int((h - side) / 2.0 + .5);
    const auto* pixels = Pixels();
    if (side < 8 || side > 256 || l < 0 || t < 0 || l + side > width || t + side > height || !pixels)
        return 0;
    return otb_tray_hash(pixels, width, height, l, t, side);
}

void RemoveBackground(std::vector<uint32_t>& pixels, int side) {
    if (pixels.size() >= size_t(side) * size_t(side) && side > 0) {
        otb_tray_remove_background(pixels.data(), side);
    }
}

// TrayIconPixels.Extract: the button's middle 82 %, background removed, cut to what is visible.
TrayIconImage Extract(const Frame& frame, const RECT& button) {
    TrayIconImage image;
    int width = button.right - button.left, height = button.bottom - button.top;
    if (button.left < frame.bounds.left || button.top < frame.bounds.top || button.right > frame.bounds.right || button.bottom > frame.bounds.bottom)
        return image;
    int side = int(std::min(width, height) * .82);
    if (side < 8 || side > 256) return image;
    int left = int(button.left - frame.bounds.left + (width - side) / 2.0 + .5), top = int(button.top - frame.bounds.top + (height - side) / 2.0 + .5);
    const auto* source = frame.Pixels();
    if (!source || left < 0 || top < 0 || left + side > frame.width || top + side > frame.height)
        return image;
    std::vector<uint32_t> pixels(size_t(side) * side);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) pixels[size_t(y) * side + x] = source[size_t(top + y) * frame.width + left + x] & 0xFFFFFFu;
    RemoveBackground(pixels, side);
    int l = side, t = side, r = -1, b = -1, visible = 0;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            if (pixels[size_t(y) * side + x] >> 24) {
                ++visible;
                l = std::min(l, x);
                r = std::max(r, x);
                t = std::min(t, y);
                b = std::max(b, y);
            }
    if (visible < 4) return image;
    image.width = r - l + 1;
    image.height = b - t + 1;
    image.pixels.reserve(size_t(image.width) * image.height);
    for (int y = t; y <= b; ++y)
        for (int x = l; x <= r; ++x) {
            uint32_t pixel = pixels[size_t(y) * side + x], alpha = pixel >> 24, result = alpha << 24;
            for (int shift = 0; shift < 24; shift += 8) result |= ((pixel >> shift & 255) * alpha / 255) << shift;
            image.pixels.push_back(result);
        }
    return image;
}

}  // namespace otb::tray_detail
