#pragma once
#include <string>

#include "gfx/Graphics.h"

namespace otb {

enum class Align { Leading, Center, Trailing };

// DirectWrite text with cached formats. The UI font is Segoe UI Variable when present (Windows 11) and Segoe UI
// otherwise; Hangul falls back through the system font fallback. Symbols come from Segoe Fluent Icons or, before
// Windows 11, Segoe MDL2 Assets.
class Text {
public:
    static IDWriteTextFormat* Format(float size, DWRITE_FONT_WEIGHT weight, Align align);
    static IDWriteTextFormat* Symbols(float size);
    static void Draw(ID2D1DeviceContext* context, const std::wstring& text, IDWriteTextFormat* format, const D2D1_RECT_F& box,
                     ID2D1Brush* brush);
};

}  // namespace otb
