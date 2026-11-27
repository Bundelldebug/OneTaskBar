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
    // The system message font (NONCLIENTMETRICS lfMessageFont: "맑은 고딕" on Korean Windows), which the C# app's
    // TextBlocks use through SystemFonts.MessageFontFamily. `top` aligns the line to the top of the box instead of
    // centring it, as WPF's DrawText at a point.
    static IDWriteTextFormat* Message(float size, DWRITE_FONT_WEIGHT weight, Align align, bool top = false);
    static const wchar_t* MessageFamily();
    static void Draw(ID2D1DeviceContext* context, const std::wstring& text, IDWriteTextFormat* format, const D2D1_RECT_F& box,
                     ID2D1Brush* brush);
};

}  // namespace otb
