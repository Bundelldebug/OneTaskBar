#pragma once
#include "gfx/Graphics.h"
#include "ui/Draw.h"

#include <list>
#include <string>
#include <unordered_map>

namespace otb::settings {

struct TextStyle {
    float size, width, height, line = 0;
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
    Align align = Align::Leading;
    bool wrap = false, top = false, trim = false;
    bool operator==(const TextStyle&) const = default;
};

// UI thread only, owned by one settings window, bounded and cleared when hidden. No static COM resources.
class PaintCache {
public:
    void Bind(ID2D1DeviceContext* context);
    void Clear();
    Com<IDWriteTextLayout> Layout(const std::wstring& text, const TextStyle& style);
    Com<ID2D1SolidColorBrush> Brush(ID2D1DeviceContext* context, D2D1_COLOR_F color);
    size_t LayoutCount() const { return layouts.size(); }
    size_t BrushCount() const { return brushes.size(); }

private:
    struct TextEntry {
        size_t hash;
        std::wstring text;
        TextStyle style;
        Com<IDWriteTextLayout> layout;
    };
    struct BrushEntry {
        D2D1_COLOR_F color;
        Com<ID2D1SolidColorBrush> brush;
    };
    std::list<TextEntry> layouts;
    std::unordered_multimap<size_t, std::list<TextEntry>::iterator> index;
    std::list<BrushEntry> brushes;
    Com<IUnknown> deviceIdentity;
};

class PaintScope {
public:
    PaintScope(PaintCache& cache, ID2D1DeviceContext* context, bool enabled = true);
    ~PaintScope();
    PaintScope(const PaintScope&) = delete;
    PaintScope& operator=(const PaintScope&) = delete;
private:
    PaintCache* previous;
    ID2D1DeviceContext* previousContext;
};

Com<IDWriteTextLayout> PaintLayout(const std::wstring& text, const TextStyle& style);
Com<ID2D1SolidColorBrush> PaintBrush(ID2D1DeviceContext* context, D2D1_COLOR_F color);
void MadePaintLayout();
void MadePaintBrush();

}  // namespace otb::settings
