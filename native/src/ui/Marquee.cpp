#include "ui/Marquee.h"

#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {
void Marquee::DrawScrollingText(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, D2D1_COLOR_F& color,
    const double& distance, double& offset) {
    moving = false;
    if (distance > .5) {
        const auto now = GetTickCount64();
        if (!powerChecked || now - powerChecked >= 1000) {
            SYSTEM_POWER_STATUS power{};
            battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
            powerChecked = now;
        }
        const double travel = distance / 25, cycle = 2.4 + travel * 2, elapsed = (now - start) / 1000.0;
        const bool done = battery && elapsed >= cycle;
        const double phase = std::fmod(elapsed, cycle);
        moving = style::Animations() && !done;
        offset = !moving ? 0 : phase < 1.2 ? 0 : phase < 1.2 + travel ? (phase - 1.2) * 25
                                    : phase < 2.4 + travel ? distance : std::max(0.0, distance - (phase - 2.4 - travel) * 25);
    }
    Com<ID2D1Device> drawDevice;
    context->GetDevice(drawDevice.Put());
    auto identity = drawDevice.As<IUnknown>();
    if (identity.Get() != device.Get()) {
        brush.Reset();
        device = std::move(identity);
    }
    if (!brush) {
        if (FAILED(context->CreateSolidColorBrush(color, brush.Put()))) return;
        ++brushes;
    } else brush->SetColor(color);
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    context->DrawTextLayout(D2D1::Point2F(box.left - float(offset), box.top), layout.Get(), brush.Get());
    context->PopAxisAlignedClip();
}

void Marquee::Draw(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box, D2D1_COLOR_F color, bool centred, float centreAt) {
    const auto& value = loc::T(text);
    const float width = box.right - box.left, high = box.bottom - box.top;
    if (width <= 1 || high <= 1 || value.empty()) {
        Rest();
        return;
    }
    if (!layout || value != shown || std::abs(width - room) > .5f || std::abs(high - height) > .5f || size != fontSize || weight != fontWeight || centred != centre) {
        shown = value;
        room = width;
        height = high;
        fontSize = size;
        fontWeight = weight;
        centre = centred;
        start = GetTickCount64();
        auto* format = Text::Message(size, weight, Align::Leading);
        layout.Reset();
        if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(value.c_str(), UINT32(value.size()), format, 4000, high, layout.Put()))) return;
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        natural = metrics.widthIncludingTrailingWhitespace;
        layout->SetMaxWidth(std::max(width, natural + 2));
        if (natural - width <= .5f) layout->SetMaxWidth(width);
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        ++layouts;
    }
    const double distance = natural - width;
    double offset = centred && natural <= width ? -std::clamp((centreAt < 0 ? width / 2 : centreAt - box.left) - natural / 2, 0.f, width - natural) : 0;
    return DrawScrollingText(context, box, color, distance, offset);
}
}  // namespace otb
