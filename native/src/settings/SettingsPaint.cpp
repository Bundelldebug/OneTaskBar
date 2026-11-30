#include "settings/SettingsPaint.h"
#include "ui/Loc.h"

#include <cmath>
#include <cwchar>

#include "ui/Text.h"

namespace otb::settings {

Palette PaletteFor(bool dark) {
    if (dark)
        return {Rgb(0x101114), Rgb(0x1C1D22), Rgb(0x36373D), Rgb(0xF6F6F8), Rgb(0xC4C4CD),
                Rgb(0x3478FD), Rgb(0x30333D), Rgb(0xFF8585), Rgb(0x9E9EA6), Rgb(0xFFFFFF)};
    return {Rgb(0xF3F3F6), Rgb(0xFFFFFF), Rgb(0xE2E2E6), Rgb(0x161619), Rgb(0x5A5A64),
            Rgb(0x3478FD), Rgb(0xE9EDF5), Rgb(0xC52E40), Rgb(0x9E9EA6), Rgb(0xFFFFFF)};
}

D2D1_COLOR_F Argb(const std::wstring& value, UINT32 fallback) {
    if (value.size() == 9 && value[0] == L'#') {
        UINT32 bits = UINT32(std::wcstoul(value.c_str() + 1, nullptr, 16));
        return Rgb(bits & 0xFFFFFF, float(bits >> 24) / 255.f);
    }
    return Rgb(fallback);
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    if (!context) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Stroke(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color, float width) {
    if (!context) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    float half = width / 2;
    D2D1_RECT_F inside = D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inside, radius - half, radius - half), brush.Get(), width);
}

void Disc(ID2D1DeviceContext* context, float x, float y, float r, D2D1_COLOR_F color) {
    if (!context) return;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), brush.Get());
}

void Gradient(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_POINT_2F from, D2D1_POINT_2F to, D2D1_COLOR_F first,
              D2D1_COLOR_F second) {
    if (!context) return;
    D2D1_GRADIENT_STOP stops[] = {{0, first}, {1, second}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, 2, collection.Put()))) return;
    if (FAILED(context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection.Get(), brush.Put()))) return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Words(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align, const D2D1_RECT_F& box,
           D2D1_COLOR_F color) {
    if (context) draw::Label(context, text, size, weight, align, box, color, false);
}

float Paragraph(ID2D1DeviceContext* context, const std::wstring& source, float size, float x, float y, float width, D2D1_COLOR_F color,
                float line, Align align, DWRITE_FONT_WEIGHT weight) {
    if (source.empty()) return 0;
    const std::wstring& text = loc::T(source);
    auto* format = Text::Message(size, weight, align, true);
    Com<IDWriteTextLayout> layout;
    if (!format ||
        FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, width, 4000, layout.Put())))
        return 0;
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    if (line > 0) layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, line, line * .79f);
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    if (context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(color, brush.Put());
        context->DrawTextLayout(D2D1::Point2F(x, y), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    return std::ceil(metrics.height);
}

}  // namespace otb::settings
