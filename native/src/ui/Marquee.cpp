#include "ui/Marquee.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "gfx/Surface.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {
double Marquee::Along(double distance) {
    const auto now = GetTickCount64();
    if (!powerChecked || now - powerChecked >= 1000) {
        SYSTEM_POWER_STATUS power{};
        battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
        powerChecked = now;
    }
    const double travel = distance / 25, cycle = 2.4 + travel * 2, elapsed = (FrameClock::Milliseconds() - start) / 1000.0;
    const bool done = battery && elapsed >= cycle;
    const double phase = std::fmod(elapsed, cycle);
    moving = style::Animations() && !done;
    return !moving ? 0 : phase < 1.2 ? 0 : phase < 1.2 + travel ? (phase - 1.2) * 25
                       : phase < 2.4 + travel ? distance : std::max(0.0, distance - (phase - 2.4 - travel) * 25);
}

bool Marquee::Step(Surface& host, const Surface::Spot& spot, bool within) {
    const double distance = natural - room;
    if (!layout || distance <= .5) {
        Lower();
        return false;
    }
    const double offset = Along(distance);
    if (!moving) {
        Lower();
        return false;
    }
    const float scale = host.Scale() * spot.scale;  // the title's own DIPs to pixels
    const auto on = spot.Of(place);
    const LONG left = LONG(std::floor(on.left * host.Scale())), top = LONG(std::floor(on.top * host.Scale()));
    const RECT box{left, top, LONG(std::ceil(on.right * host.Scale())), LONG(std::ceil(on.bottom * host.Scale()))};
    if (!pictured || !picture.Made() || pictureScale != scale || !(pictureSpot == spot) || std::memcmp(&pictureBox, &place, sizeof(place)) || std::memcmp(&pictureInk, &ink, sizeof(ink))) {
        const int width = int(std::ceil((natural + 3) * scale)) + 2, high = int(box.bottom - box.top);
        if (width > 8192 || !picture.Make(host, width, high, 1, within)) return false;
        picture.Draw(0, {0, 0, width, high}, [&](ID2D1DeviceContext* context) {
            Com<ID2D1SolidColorBrush> words;
            context->CreateSolidColorBrush(ink, words.Put());
            D2D1_MATRIX_3X2_F base{};
            context->GetTransform(&base);
            context->SetTransform(D2D1::Matrix3x2F::Scale(spot.scale, spot.scale) * base);
            if (words) context->DrawTextLayout(D2D1::Point2F((on.left - left / host.Scale()) / spot.scale, (on.top - top / host.Scale()) / spot.scale), layout.Get(), words.Get());
            context->SetTransform(base);
        });
        picture.Window(box);
        pictured = true;
        pictureScale = scale;
        pictureSpot = spot;
        pictureBox = place;
        pictureInk = ink;
    }
    picture.Move(0, -float(offset * scale), 0);
    picture.Show(true);
    return true;
}

void Marquee::DrawScrollingText(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, D2D1_COLOR_F& color,
    const double& distance, double& offset) {
    moving = false;
    if (distance > .5) offset = Along(distance);
    before = distance > .5 ? float(offset) : 0;
    after = distance > .5 ? float(distance - offset) : 0;
    if (std::memcmp(&place, &box, sizeof(place)) || std::memcmp(&ink, &color, sizeof(ink))) {
        // It stands elsewhere or in another colour: drawn here until the picture is made again.
        Lower();
        place = box;
        ink = color;
    }
    if (picture.Shown()) return;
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
        picture.Show(false);
        pictured = false;
        shown = value;
        room = width;
        height = high;
        fontSize = size;
        fontWeight = weight;
        centre = centred;
        start = FrameClock::Milliseconds();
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
