#include "ui/Readability.h"

#include <algorithm>
#include <cmath>

#include "ui/Style.h"

namespace otb {

namespace {
constexpr int kSteps = 5, kGrid = 8;
constexpr float kGap = 8, kStrip = 28;
}  // namespace

double readability::Around(const RECT& box, float scale) {
    int gap = int(std::lround(kGap * scale)), strip = int(std::lround(kStrip * scale));
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), &info);
    const RECT strips[] = {{box.left - gap - strip, box.top, box.left - gap, box.bottom},
                           {box.right + gap, box.top, box.right + gap + strip, box.bottom},
                           {box.left, box.top - gap - strip, box.right, box.top - gap},
                           {box.left, box.bottom + gap, box.right, box.bottom + gap + strip}};
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, kGrid, kGrid);
    HGDIOBJ old = SelectObject(memory, bitmap);
    // Nearest-neighbour: a halftone shrink of a tall strip of a large screen takes tens of milliseconds.
    SetStretchBltMode(memory, COLORONCOLOR);
    double total = 0;
    int count = 0;
    for (const RECT& area : strips) {
        RECT clipped;
        if (!IntersectRect(&clipped, &area, &info.rcMonitor) || clipped.right - clipped.left < 10 || clipped.bottom - clipped.top < 10) continue;
        if (!StretchBlt(memory, 0, 0, kGrid, kGrid, screen, clipped.left, clipped.top, clipped.right - clipped.left, clipped.bottom - clipped.top, SRCCOPY))
            continue;
        for (int y = 0; y < kGrid; ++y)
            for (int x = 0; x < kGrid; ++x) {
                COLORREF pixel = GetPixel(memory, x, y);
                total += (.2126 * GetRValue(pixel) + .7152 * GetGValue(pixel) + .0722 * GetBValue(pixel)) / 255.0;
                ++count;
            }
    }
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return count ? total / count : -1;
}

int readability::At(HWND window, float scale) {
    RECT box;
    if (!style::Fluid() || !GetWindowRect(window, &box)) return 0;
    return Level(Around(box, scale));
}

int readability::Level(double brightness) {
    // The light Fluid mode writes in dark ink: there a dark screen behind is what works against the words.
    if (style::Day() && brightness >= 0) brightness = 1 - brightness;
    return brightness < .55 ? 0 : std::min(kSteps - 1, 1 + int(std::floor((brightness - .55) / .1)));
}

}  // namespace otb
