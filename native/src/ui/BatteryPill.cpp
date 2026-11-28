#include "ui/BatteryPill.h"

#include <algorithm>
#include <string>

#include "ui/Glyphs.h"
#include "ui/Text.h"

namespace otb {

namespace {

D2D1_COLOR_F Hex(UINT32 argb) {
    return D2D1::ColorF(((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, (argb >> 24) / 255.f);
}

float Width(const std::wstring& text, IDWriteTextFormat* format) {
    Com<IDWriteTextLayout> layout;
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, 1000, 100, layout.Put())))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

}  // namespace

int BatteryLevel(bool& connected) {
    SYSTEM_POWER_STATUS power{};
    connected = false;
    if (!GetSystemPowerStatus(&power) || power.BatteryLifePercent > 100) return -1;
    connected = power.ACLineStatus == 1;
    return power.BatteryLifePercent;
}

void DrawBatteryPill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int level, bool connected) {
    float height = rect.bottom - rect.top, width = rect.right - rect.left;
    auto capsule = D2D1::RoundedRect(rect, height / 2, height / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Hex(0x667B8581), brush.Put());
    context->FillRoundedRectangle(capsule, brush.Get());
    bool low = level >= 0 && level <= 20 && !connected;
    float fill = width * std::max(0, level) / 100.f;
    if (fill > 0) {
        Com<ID2D1RoundedRectangleGeometry> outline;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(capsule, outline.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get()), nullptr);
        brush->SetColor(Hex(low ? 0xFFB92835 : 0xFF19221E));
        context->FillRectangle(D2D1::RectF(rect.left, rect.top, rect.left + fill, rect.bottom), brush.Get());
        context->PopLayer();
    }
    std::wstring label = level >= 0 ? std::to_wstring(level) : L"–";
    float size = height * .61f, glyph = height * .53f, gap = height * .055f;
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
    float text = Width(label, format);
    float group = text + (connected ? glyph + gap : 0), x = rect.left + (width - group) / 2;
    if (group > width - 8) {
        size *= std::max(.5f, (width - 8) / group);
        format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
        text = Width(label, format);
        group = text + (connected ? glyph + gap : 0);
        x = rect.left + (width - group) / 2;
    }
    D2D1_COLOR_F white = D2D1::ColorF(1, 1, 1);
    if (connected) {
        // Paint.Icon draws at the given size; glyphs::Draw takes a Glyph element's size (2 larger).
        glyphs::Draw(context, "bolt", white, D2D1::Point2F(x + glyph / 2, rect.top + height / 2), glyph + 2);
        x += glyph + gap;
    }
    brush->SetColor(white);
    Text::Draw(context, label, format, D2D1::RectF(x, rect.top - 4, x + text + 2, rect.bottom + 4), brush.Get());
}

}  // namespace otb
