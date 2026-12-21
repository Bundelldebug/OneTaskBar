#include "ui/Readability.h"

#include <algorithm>
#include <cmath>

#include "core/RustCore.h"
#include "core/ThreadLocal.h"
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
    struct Scratch {
        HDC memory = nullptr;
        HBITMAP bitmap = nullptr;
        HGDIOBJ old = nullptr;
        void* bits = nullptr;
        ~Scratch() {
            if (memory && old) SelectObject(memory, old);
            if (bitmap) DeleteObject(bitmap);
            if (memory) DeleteDC(memory);
        }
    };
    // The sampling worker may exit immediately after this call. Own the DIB and DC
    // through Windows FLS so emulated TLS teardown cannot invalidate their owner.
    static ThreadLocal<Scratch> storage;
    auto& scratch = storage.Get();
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    if (!scratch.memory) {
        scratch.memory = CreateCompatibleDC(screen);
        if (scratch.memory) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = kGrid;
            bmi.bmiHeader.biHeight = -kGrid;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            scratch.bitmap = CreateDIBSection(scratch.memory, &bmi, DIB_RGB_COLORS, &scratch.bits, nullptr, 0);
            if (scratch.bitmap) {
                scratch.old = SelectObject(scratch.memory, scratch.bitmap);
                // Nearest-neighbour: a halftone shrink of a tall strip of a large screen takes tens of milliseconds.
                SetStretchBltMode(scratch.memory, COLORONCOLOR);
            }
        }
    }
    double total = 0;
    int stripsRead = 0;
    if (scratch.memory && scratch.bitmap && scratch.bits) {
        for (const RECT& area : strips) {
            RECT clipped;
            if (!IntersectRect(&clipped, &area, &info.rcMonitor) || clipped.right - clipped.left < 10 || clipped.bottom - clipped.top < 10) continue;
            if (!StretchBlt(scratch.memory, 0, 0, kGrid, kGrid, screen, clipped.left, clipped.top, clipped.right - clipped.left, clipped.bottom - clipped.top, SRCCOPY))
                continue;
            double lum = otb_mean_luminance_bgra(static_cast<const uint8_t*>(scratch.bits), kGrid * kGrid);
            if (lum >= 0) {
                total += lum;
                ++stripsRead;
            }
        }
    }
    ReleaseDC(nullptr, screen);
    return stripsRead ? total / stripsRead : -1;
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
