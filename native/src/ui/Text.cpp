#include "ui/Text.h"

#include <map>
#include <tuple>

namespace otb {

namespace {

bool FontExists(const wchar_t* family) {
    Com<IDWriteFontCollection> fonts;
    if (FAILED(Graphics::Instance().Write()->GetSystemFontCollection(fonts.Put(), FALSE))) return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    fonts->FindFamilyName(family, &index, &exists);
    return exists != FALSE;
}

const wchar_t* UiFamily() {
    static const wchar_t* family = FontExists(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    return family;
}

const wchar_t* SymbolFamily() {
    static const wchar_t* family = FontExists(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    return family;
}

IDWriteTextFormat* Make(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight, Align align) {
    using Key = std::tuple<const wchar_t*, int, int, int>;
    static std::map<Key, Com<IDWriteTextFormat>> cache;
    Key key{family, int(size * 10), int(weight), int(align)};
    auto found = cache.find(key);
    if (found != cache.end()) return found->second.Get();
    Com<IDWriteTextFormat> format;
    Graphics::Instance().Write()->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size,
                                                  L"ko-kr", format.Put());
    if (format) {
        format->SetTextAlignment(align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                                 : align == Align::Trailing ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                            : DWRITE_TEXT_ALIGNMENT_LEADING);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return (cache[key] = format).Get();
}

}  // namespace

IDWriteTextFormat* Text::Format(float size, DWRITE_FONT_WEIGHT weight, Align align) { return Make(UiFamily(), size, weight, align); }

IDWriteTextFormat* Text::Symbols(float size) { return Make(SymbolFamily(), size, DWRITE_FONT_WEIGHT_NORMAL, Align::Center); }

void Text::Draw(ID2D1DeviceContext* context, const std::wstring& text, IDWriteTextFormat* format, const D2D1_RECT_F& box,
                ID2D1Brush* brush) {
    if (!format || text.empty()) return;
    context->DrawText(text.c_str(), UINT32(text.size()), format, box, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

}  // namespace otb
