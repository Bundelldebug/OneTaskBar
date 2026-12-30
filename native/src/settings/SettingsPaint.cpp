#include "settings/SettingsPaint.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "ui/Access.h"
#include "ui/Loc.h"

#include <cmath>
#include <cwchar>

#include "ui/Text.h"

namespace otb::settings {
namespace {
thread_local PaintStats* measured = nullptr;
}
void MadePaintBrush() {
    if (measured)
        ++measured->brushes;
}
void MadePaintLayout() {
    if (measured)
        ++measured->layouts;
}
void MeasurePaint(PaintStats* statistics) {
    measured = statistics;
}

Palette PaletteFor(bool dark) {
    if (dark)
        return {Rgb(colour::kSettingsDark), Rgb(colour::kSlate), Rgb(colour::kSettingsDarkStroke), Rgb(colour::kSettingsDarkInk), Rgb(colour::kSettingsDarkMuted),
                Rgb(colour::kSettingsDarkAccent), Rgb(colour::kSettingsDarkTint), Rgb(colour::kSettingsDarkRed), Rgb(colour::kSettingsDarkFaint), Rgb(colour::kWhite)};
    return {Rgb(colour::kSettingsLight), Rgb(colour::kWhite), Rgb(colour::kSettingsStroke), Rgb(colour::kSettingsInk), Rgb(colour::kSettingsMuted),
            Rgb(colour::kSettingsAccent), Rgb(colour::kSettingsTint), Rgb(colour::kSettingsRed), Rgb(colour::kSettingsFaint), Rgb(colour::kWhite)};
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
    auto brush = PaintBrush(context, color);
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Stroke(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color, float width) {
    if (!context) return;
    auto brush = PaintBrush(context, color);
    float half = width / 2;
    D2D1_RECT_F inside = D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inside, radius - half, radius - half), brush.Get(), width);
}

void Disc(ID2D1DeviceContext* context, float x, float y, float r, D2D1_COLOR_F color) {
    if (!context) return;
    auto brush = PaintBrush(context, color);
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), brush.Get());
}

void Gradient(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_POINT_2F from, D2D1_POINT_2F to, D2D1_COLOR_F first,
              D2D1_COLOR_F second) {
    if (!context) return;
    D2D1_GRADIENT_STOP stops[] = {{0, first}, {1, second}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (!(collection = gradient::Stops(context, stops, 2))) return;
    if (FAILED(context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection.Get(), brush.Put()))) return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Words(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align, const D2D1_RECT_F& box,
           D2D1_COLOR_F color) {
    if (!context || text.empty())
        return;
    access::Said(loc::T(text));
    TextStyle style{size, box.right - box.left, box.bottom - box.top, 0, weight, align, false, false, true};
    auto layout = PaintLayout(loc::T(text), style);
    if (!layout)
        return;
    auto brush = PaintBrush(context, color);
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    context->DrawTextLayout(D2D1::Point2F(box.left, box.top), layout.Get(), brush.Get());
    context->PopAxisAlignedClip();
}

float Paragraph(ID2D1DeviceContext* context, const std::wstring& source, float size, float x, float y, float width, D2D1_COLOR_F color,
                float line, Align align, DWRITE_FONT_WEIGHT weight) {
    if (source.empty()) return 0;
    const std::wstring& text = loc::T(source);
    if (context) access::Said(text);
    TextStyle style{size, width, 4000, line, weight, align, true, true, false};
    auto layout = PaintLayout(text, style);
    if (!layout)
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    if (context) {
        auto brush = PaintBrush(context, color);
        context->DrawTextLayout(D2D1::Point2F(x, y), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    return std::ceil(metrics.height);
}

}  // namespace otb::settings
