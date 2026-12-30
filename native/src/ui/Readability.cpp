#include "ui/Readability.h"

#include <algorithm>
#include <cmath>

#include "core/RustCore.h"
#include "core/ThreadLocal.h"
#include "ui/ScreenLuminance.h"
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
    // The sampling worker may exit immediately after this call. Own the DIB and DC
    // through Windows FLS so emulated TLS teardown cannot invalidate their owner.
    static ThreadLocal<LuminanceScratch> storage;
    auto& scratch = storage.Get();
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    // Nearest-neighbour: a halftone shrink of a tall strip of a large screen takes tens of milliseconds.
    PrepareScratch(scratch, screen, kGrid, kGrid, COLORONCOLOR);
    double total = 0;
    int stripsRead = 0;
    // Every look at the screen waits for the graphics card (5 to 6 ms, whatever its size), so the strips are taken from
    // one look at the piece of the screen that holds them all.
    RECT held{}, whole{box.left - gap - strip, box.top - gap - strip, box.right + gap + strip, box.bottom + gap + strip};
    LuminanceScratch look;
    if (IntersectRect(&held, &whole, &info.rcMonitor)) PrepareScratch(look, screen, held.right - held.left, held.bottom - held.top, COLORONCOLOR);
    const bool looked = look.memory && look.bits &&
                        BitBlt(look.memory, 0, 0, held.right - held.left, held.bottom - held.top, screen, held.left, held.top, SRCCOPY);
    if (looked && scratch.memory && scratch.bitmap && scratch.bits) {
        for (const RECT& area : strips) {
            RECT clipped;
            if (!IntersectRect(&clipped, &area, &info.rcMonitor) || clipped.right - clipped.left < 10 || clipped.bottom - clipped.top < 10) continue;
            if (!StretchBlt(scratch.memory, 0, 0, kGrid, kGrid, look.memory, clipped.left - held.left, clipped.top - held.top, clipped.right - clipped.left, clipped.bottom - clipped.top, SRCCOPY))
                continue;
            GdiFlush();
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
    return GetWindowRect(window, &box) ? For(box, scale) : 0;
}

// Only the Fluid field has steps. The glass of 9.5 and before keeps its one film whatever is behind it: darker steps
// over a bright window (A1C9) made Start and the quick settings look muddy, and the owner wants the glass as it was.
int readability::For(const RECT& box, float scale) { return style::Fluid() ? Level(Around(box, scale)) : 0; }

int readability::Level(double brightness) {
    // The light Fluid mode writes in dark ink: there a dark screen behind is what works against the words.
    if (style::Day() && brightness >= 0) brightness = 1 - brightness;
    return brightness < .55 ? 0 : std::min(kSteps - 1, 1 + int(std::floor((brightness - .55) / .1)));
}

}  // namespace otb
