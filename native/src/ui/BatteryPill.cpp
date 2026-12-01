#include "ui/BatteryPill.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/Glyphs.h"
#include "ui/Motion.h"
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

bool ChargeAt(double seconds, BatteryCharge& charge) {
    // Out in 270 ms (KeySpline .18,.8,.2,1), held until 3.3 s, back by 3.8 s (.2,0,.18,1).
    if (seconds >= 3.85) return false;
    if (seconds < .27) charge.morph = float(KeySpline(.18, .8, .2, 1, seconds / .27));
    else if (seconds < 3.3) charge.morph = 1;
    else charge.morph = float(1 - KeySpline(.2, 0, .18, 1, std::min(1.0, (seconds - 3.3) / .5)));
    charge.phase = float(std::fmod(seconds, 1.6) / 1.6);
    charge.reveal = float(std::clamp((seconds - .2) / .55, 0.0, 1.0));
    return true;
}

void DrawBatteryPill(ID2D1DeviceContext* context, const D2D1_RECT_F& at, int level, bool connected, const BatteryCharge* charge) {
    D2D1_RECT_F rect = at;
    if (charge) {
        // The right edge stays on the icon; only the capsule grows.
        float grownWidth = (at.right - at.left) + (std::max(at.right - at.left, charge->expandedWidth) - (at.right - at.left)) * charge->morph;
        float tall = (at.bottom - at.top) + (std::max(at.bottom - at.top, charge->expandedHeight) - (at.bottom - at.top)) * charge->morph;
        float middle = (at.top + at.bottom) / 2;
        rect = D2D1::RectF(at.right - grownWidth, middle - tall / 2, at.right, middle + tall / 2);
    }
    float height = rect.bottom - rect.top, width = rect.right - rect.left;
    auto capsule = D2D1::RoundedRect(rect, height / 2, height / 2);
    Com<ID2D1SolidColorBrush> brush;
    if (level < 0 && desktopWatts > 0) {
        context->CreateSolidColorBrush(Hex(0xFF19221E), brush.Put());
        context->FillRoundedRectangle(capsule, brush.Get());
        std::wstring watts = std::to_wstring(desktopWatts) + L" W";
        auto* digits = Text::Message(height * .55f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
        brush->SetColor(D2D1::ColorF(1, 1, 1));
        Text::Draw(context, watts, digits, D2D1::RectF(rect.left, rect.top - 4, rect.right, rect.bottom + 4), brush.Get());
        return;
    }
    context->CreateSolidColorBrush(Hex(charge ? 0xFF5F7470 : 0x667B8581), brush.Put());
    context->FillRoundedRectangle(capsule, brush.Get());
    bool low = level >= 0 && level <= 20 && !connected && !charge;
    float fill = width * std::max(0, level) / 100.f * (charge ? charge->reveal : 1);
    if (fill > 0) {
        Com<ID2D1RoundedRectangleGeometry> outline;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(capsule, outline.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get()), nullptr);
        brush->SetColor(Hex(low ? 0xFFB92835 : 0xFF19221E));
        auto filled = D2D1::RectF(rect.left, rect.top, rect.left + fill, rect.bottom);
        if (charge) {
            // BatteryPill.ChargeBrush: purple, cyan and blue trading places along the capsule.
            float blend = (std::sin(charge->phase * 6.2831853f) + 1) / 2;
            auto mix = [blend](UINT32 a, UINT32 b) {
                D2D1_COLOR_F x = Hex(a), y = Hex(b);
                return D2D1::ColorF(x.r + (y.r - x.r) * blend, x.g + (y.g - x.g) * blend, x.b + (y.b - x.b) * blend);
            };
            const UINT32 purple = 0xFF9D70FF, cyan = 0xFF1BDBF1, blue = 0xFF1D26F6;
            D2D1_GRADIENT_STOP stops[] = {{0.f, mix(purple, cyan)}, {.48f, mix(cyan, blue)}, {1.f, mix(blue, purple)}};
            Com<ID2D1GradientStopCollection> collection;
            Com<ID2D1LinearGradientBrush> run;
            context->CreateGradientStopCollection(stops, 3, collection.Put());
            if (collection)
                context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(rect.left, 0), D2D1::Point2F(rect.left + fill, 0)),
                                                   collection.Get(), run.Put());
            if (run) context->FillRectangle(filled, run.Get());
        } else {
            context->FillRectangle(filled, brush.Get());
        }
        context->PopLayer();
    }
    std::wstring label = level >= 0 ? std::to_wstring(level) : L"–";
    float size = height * .61f, glyph = height * .53f, gap = height * .055f;
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
    float text = Width(label, format);
    if (charge) connected = true;
    float group = text + (connected ? glyph + gap : 0), x = rect.left + (width - group) / 2;
    if (group > width - 8) {
        size *= std::max(.5f, (width - 8) / group);
        format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
        text = Width(label, format);
        group = text + (connected ? glyph + gap : 0);
        x = rect.left + (width - group) / 2;
    }
    D2D1_COLOR_F white = D2D1::ColorF(1, 1, 1);
    if (charge) connected = true;
    if (connected) {
        // Paint.Icon draws at the given size; glyphs::Draw takes a Glyph element's size (2 larger).
        glyphs::Draw(context, "bolt", white, D2D1::Point2F(x + glyph / 2, rect.top + height / 2), glyph + 2);
        x += glyph + gap;
    }
    brush->SetColor(white);
    Text::Draw(context, label, format, D2D1::RectF(x, rect.top - 4, x + text + 2, rect.bottom + 4), brush.Get());
}

}  // namespace otb
