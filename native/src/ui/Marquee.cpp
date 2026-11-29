#include "ui/Marquee.h"

#include <algorithm>
#include <cmath>

#include "ui/Draw.h"

namespace otb {

void Marquee::Draw(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box, D2D1_COLOR_F color, bool centred) {
    float width = box.right - box.left, natural = draw::TextWidth(text, size, weight);
    double distance = natural - width;
    if (distance <= .5 || width <= 1) {
        Rest();
        draw::Label(context, text, size, weight, centred ? Align::Center : Align::Leading, box, color, false);
        return;
    }
    if (text != shown || std::abs(width - room) > .5f) {
        shown = text;
        room = width;
        start = GetTickCount64();
    }
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    SYSTEM_POWER_STATUS power{};
    bool battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
    double travel = distance / 25, cycle = 2.4 + travel * 2, elapsed = (GetTickCount64() - start) / 1000.0;
    bool done = battery && elapsed >= cycle;
    double phase = std::fmod(elapsed, cycle);
    double offset = !animations || done ? 0
                    : phase < 1.2       ? 0
                    : phase < 1.2 + travel ? (phase - 1.2) * 25
                    : phase < 2.4 + travel ? distance
                                           : std::max(0.0, distance - (phase - 2.4 - travel) * 25);
    moving = animations && !done;
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    draw::Label(context, text, size, weight, Align::Leading, D2D1::RectF(box.left - float(offset), box.top, box.left - float(offset) + natural + 2, box.bottom), color, false);
    context->PopAxisAlignedClip();
}

}  // namespace otb
