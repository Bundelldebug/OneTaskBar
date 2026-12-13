#include "system/TrayPixels.h"
#include <algorithm>
#include <cstdlib>
#include <deque>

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
    uint64_t hash = 14695981039346656037ull;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            hash ^= pixels[size_t(t + y) * width + l + x] & 0xFFFFFFu;
            hash *= 1099511628211ull;
        }
    return hash ? hash : 1;
}
int Spread(uint32_t a, uint32_t b) {
    int blue = std::abs(int(a & 255) - int(b & 255)), green = std::abs(int(a >> 8 & 255) - int(b >> 8 & 255)),
        red = std::abs(int(a >> 16 & 255) - int(b >> 16 & 255));
    return std::max(blue, std::max(green, red));
}

static void ClassifyBackground(auto& pixels, auto& back, auto& cleared, auto& around, auto& source, double& reference) {
    // Two pixels deep from the cleared area is where the shell's smoothing lies.
    std::vector<int> depth(pixels.size());
    std::deque<int> frontier;
    for (int pixel = 0; pixel < int(pixels.size()); ++pixel)
        if (cleared[pixel]) frontier.push_back(pixel);
    while (!frontier.empty()) {
        int pixel = frontier.front();
        frontier.pop_front();
        int reached = cleared[pixel] ? 0 : depth[pixel];
        if (reached >= 2) continue;
        int next[4];
        around(pixel, next);
        for (int other : next) {
            if (other < 0 || cleared[other] || depth[other]) continue;
            depth[other] = reached + 1;
            frontier.push_back(other);
        }
    }
    for (size_t pixel = 0; pixel < pixels.size(); ++pixel) {
        if (!depth[pixel] || cleared[pixel]) continue;
        double alpha = std::min(1.0, Spread(source[pixel], back) / reference);
        if (alpha >= .97) continue;
        if (alpha < .05) {
            pixels[pixel] = 0;
            continue;
        }
        // The background taken back out of the blended colour.
        uint32_t result = uint32_t(alpha * 255 + .5) << 24;
        for (int shift = 0; shift < 24; shift += 8) {
            double value = (int(source[pixel] >> shift & 255) - int(back >> shift & 255) * (1 - alpha)) / alpha;
            result |= uint32_t(std::clamp(value, 0.0, 255.0)) << shift;
        }
        pixels[pixel] = result;
    }
}

static void FloodBackground(auto& pixels, auto& back, auto& seen, auto& cleared, auto& queue, auto& around,
    auto& source) {
    while (!queue.empty()) {
        int pixel = queue.front();
        queue.pop_front();
        if (seen[pixel]) continue;
        seen[pixel] = 1;
        if (Spread(source[pixel], back) > 6) continue;
        pixels[pixel] = 0;
        cleared[pixel] = 1;
        int next[4];
        around(pixel, next);
        for (int other : next)
            if (other >= 0) queue.push_back(other);
    }
}

// TrayIconPixels.RemoveBackground: the connected background goes, and the edge pixels get a soft transparency from how far
// each is from the background colour. `pixels` leaves as straight-alpha BGRA.
void RemoveBackground(std::vector<uint32_t>& pixels, int side) {
    const uint32_t back = pixels[0];
    std::vector<char> seen(pixels.size()), cleared(pixels.size());
    std::deque<int> queue;
    for (int i = 0; i < side; ++i) {
        queue.push_back(i);
        queue.push_back((side - 1) * side + i);
        queue.push_back(i * side);
        queue.push_back(i * side + side - 1);
    }
    auto around = [side](int pixel, int (&next)[4]) {
        int x = pixel % side, y = pixel / side;
        next[0] = x > 0 ? pixel - 1 : -1;
        next[1] = x + 1 < side ? pixel + 1 : -1;
        next[2] = y > 0 ? pixel - side : -1;
        next[3] = y + 1 < side ? pixel + side : -1;
    };
    std::vector<uint32_t> source = pixels;
    for (auto& pixel : pixels) pixel |= 0xFF000000u;
    FloodBackground(pixels, back, seen, cleared, queue, around, source);
    // How far solid artwork sits from the background: the upper quartile of what is left.
    std::vector<int> distances;
    for (size_t pixel = 0; pixel < pixels.size(); ++pixel) {
        if (cleared[pixel]) continue;
        int distance = Spread(source[pixel], back);
        if (distance > 40) distances.push_back(distance);
    }
    if (distances.size() < 4) return;
    std::sort(distances.begin(), distances.end());
    double reference = std::max(48, distances[distances.size() * 3 / 4]);
    ClassifyBackground(pixels, back, cleared, around, source, reference);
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
