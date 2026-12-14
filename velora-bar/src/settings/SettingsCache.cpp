#include "settings/SettingsCache.h"
#include "ui/Text.h"

#include <algorithm>
#include <bit>
#include <string_view>

namespace otb::settings {
namespace {
thread_local PaintCache* active = nullptr;
thread_local ID2D1DeviceContext* activeContext = nullptr;
constexpr size_t kLayouts = 256, kBrushes = 64;

size_t Hash(const std::wstring& text, const TextStyle& style) {
    size_t result = std::hash<std::wstring_view>{}(text);
    auto add = [&](size_t value) { result ^= value + 0x9e3779b9 + (result << 6) + (result >> 2); };
    for (float value : {style.size, style.width, style.height, style.line})
        add(std::bit_cast<UINT32>(value));
    add(size_t(style.weight));
    add(size_t(style.align));
    add(size_t(style.wrap) | (size_t(style.top) << 1) | (size_t(style.trim) << 2));
    return result;
}

Com<IDWriteTextLayout> MakeLayout(const std::wstring& text, const TextStyle& style) {
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(style.size, style.weight, style.align, style.top);
    if (!format)
        return layout;
    MadePaintLayout();
    HRESULT result = Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format,
                                                                   style.width, style.height, layout.Put());
    if (FAILED(result))
        return layout;
    layout->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (style.line > 0)
        layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.line, style.line * .79f);
    if (style.trim) {
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        Com<IDWriteInlineObject> ellipsis;
        Graphics::Instance().Write()->CreateEllipsisTrimmingSign(format, ellipsis.Put());
        layout->SetTrimming(&trimming, ellipsis.Get());
    }
    return layout;
}

Com<ID2D1SolidColorBrush> MakeBrush(ID2D1DeviceContext* context, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    MadePaintBrush();
    context->CreateSolidColorBrush(color, brush.Put());
    return brush;
}
}

void PaintCache::Bind(ID2D1DeviceContext* next) {
    Com<ID2D1Device> device;
    next->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (deviceIdentity.Get() == identity.Get())
        return;
    brushes.clear();
    deviceIdentity = std::move(identity);
}

void PaintCache::Clear() {
    index.clear();
    layouts.clear();
    brushes.clear();
    deviceIdentity.Reset();
}

Com<IDWriteTextLayout> PaintCache::Layout(const std::wstring& text, const TextStyle& style) {
    size_t hash = Hash(text, style);
    auto range = index.equal_range(hash);
    for (auto candidate = range.first; candidate != range.second; ++candidate) {
        auto entry = candidate->second;
        if (entry->text == text && entry->style == style) {
            layouts.splice(layouts.begin(), layouts, entry);
            return entry->layout;
        }
    }
    auto layout = MakeLayout(text, style);
    if (!layout)
        return layout;
    layouts.push_front({hash, text, style, layout});
    index.emplace(hash, layouts.begin());
    if (layouts.size() > kLayouts) {
        auto retired = std::prev(layouts.end());
        auto old = index.equal_range(retired->hash);
        for (auto candidate = old.first; candidate != old.second; ++candidate) {
            if (candidate->second == retired) {
                index.erase(candidate);
                break;
            }
        }
        layouts.erase(retired);
    }
    return layout;
}

Com<ID2D1SolidColorBrush> PaintCache::Brush(ID2D1DeviceContext* context, D2D1_COLOR_F color) {
    auto found = std::find_if(brushes.begin(), brushes.end(), [&](const BrushEntry& entry) {
        return entry.color.r == color.r && entry.color.g == color.g && entry.color.b == color.b && entry.color.a == color.a;
    });
    if (found != brushes.end()) {
        brushes.splice(brushes.begin(), brushes, found);
        return found->brush;
    }
    auto brush = MakeBrush(context, color);
    if (brush) {
        brushes.push_front({color, brush});
        if (brushes.size() > kBrushes)
            brushes.pop_back();
    }
    return brush;
}

PaintScope::PaintScope(PaintCache& cache, ID2D1DeviceContext* context, bool enabled) : previous(active), previousContext(activeContext) {
    if (enabled)
        cache.Bind(context);
    active = enabled ? &cache : nullptr;
    activeContext = enabled ? context : nullptr;
}

PaintScope::~PaintScope() {
    active = previous;
    activeContext = previousContext;
}

Com<IDWriteTextLayout> PaintLayout(const std::wstring& text, const TextStyle& style) {
    return active ? active->Layout(text, style) : MakeLayout(text, style);
}

Com<ID2D1SolidColorBrush> PaintBrush(ID2D1DeviceContext* context, D2D1_COLOR_F color) {
    return active && context == activeContext ? active->Brush(context, color) : MakeBrush(context, color);
}

}  // namespace otb::settings
