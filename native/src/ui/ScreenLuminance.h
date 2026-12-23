#pragma once
#include <windows.h>

namespace otb {

// The small picture a piece of the screen is shrunk into. One per thread and grid size, kept between looks.
struct LuminanceScratch {
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    void* bits = nullptr;
    ~LuminanceScratch();
};

// Makes the bitmap on the first use; does nothing afterwards.
void PrepareScratch(LuminanceScratch& scratch, HDC screen, int wide, int tall, int stretchMode);

// LiquidReadability.Sample: the mean luminance (0..1) of the area shrunk to `wide` x `tall` (HALFTONE StretchBlt from the
// screen), or -1 when it could not be read. A scratch is always used with the same grid.
double ScreenLuminance(const RECT& area, int wide, int tall, LuminanceScratch& scratch);

}  // namespace otb
