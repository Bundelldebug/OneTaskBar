#pragma once
#include <string>

#include "gfx/Graphics.h"
#include "ui/Draw.h"
#include "settings/SettingsCache.h"

namespace otb::settings {

struct PaintStats {
    unsigned long long layouts = 0, brushes = 0;
};
// Scoped by an isolated settings-window benchmark; null leaves ordinary rendering unmeasured.
void MeasurePaint(PaintStats* statistics);

// AppSettingsPalette: the settings window's own colours, light or dark (Glass95.Dark).
struct Palette {
    D2D1_COLOR_F surface, card, stroke, text, muted, accent, accentLight, red, off, white;
};
Palette PaletteFor(bool dark);

inline D2D1_COLOR_F Rgb(UINT32 value, float alpha = 1) { return D2D1::ColorF(value, alpha); }
// "#AARRGGBB" as settings.json keeps colours; `fallback` when it is not one.
D2D1_COLOR_F Argb(const std::wstring& value, UINT32 fallback);

// The drawing helpers; every one does nothing while `context` is null (the measuring pass).
void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color);
void Stroke(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color, float width);
void Disc(ID2D1DeviceContext* context, float x, float y, float r, D2D1_COLOR_F color);
void Gradient(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_POINT_2F from, D2D1_POINT_2F to, D2D1_COLOR_F first,
              D2D1_COLOR_F second);
void Words(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align, const D2D1_RECT_F& box,
           D2D1_COLOR_F color);
// Wrapped text from the top of `box`'s corner, `width` wide: draws it (context not null) and returns its height.
// `line` sets a fixed line height (TextBlock.LineHeight); 0 keeps the font's.
float Paragraph(ID2D1DeviceContext* context, const std::wstring& text, float size, float x, float y, float width, D2D1_COLOR_F color,
                float line = 0, Align align = Align::Leading, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL);

}  // namespace otb::settings
