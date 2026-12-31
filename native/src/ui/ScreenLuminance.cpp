#include "ui/ScreenLuminance.h"

#include <cstdint>

#include "core/RustCore.h"

namespace otb {

LuminanceScratch::~LuminanceScratch() {
    if (memory && old) SelectObject(memory, old);
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
}

void PrepareScratch(LuminanceScratch& scratch, HDC screen, int wide, int tall, int stretchMode) {
    if (scratch.memory) return;
    scratch.memory = CreateCompatibleDC(screen);
    if (!scratch.memory) return;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = wide;
    info.bmiHeader.biHeight = -tall;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    scratch.bitmap = CreateDIBSection(scratch.memory, &info, DIB_RGB_COLORS, &scratch.bits, nullptr, 0);
    if (!scratch.bitmap) return;
    scratch.old = SelectObject(scratch.memory, scratch.bitmap);
    SetStretchBltMode(scratch.memory, stretchMode);
}

double ScreenLuminance(const RECT& area, int wide, int tall, LuminanceScratch& scratch) {
    HDC screen = GetDC(nullptr);
    if (!screen) return -1;
    PrepareScratch(scratch, screen, wide, tall, HALFTONE);
    double result = -1;
    if (scratch.memory && scratch.bitmap && scratch.bits &&
        StretchBlt(scratch.memory, 0, 0, wide, tall, screen, area.left, area.top, area.right - area.left, area.bottom - area.top, SRCCOPY)) {
        GdiFlush();
        result = otb_mean_luminance_bgra(static_cast<const uint8_t*>(scratch.bits), wide * tall);
    }
    ReleaseDC(nullptr, screen);
    return result;
}

}  // namespace otb
