#pragma once
#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>

#include <string>

namespace otb {

// MarqueeTitle: a title wider than its slot rests 1.2 s, runs to its end at 25 DIPs a second, rests 1.2 s and runs
// back. On battery it makes one pass and stays at the start. The host draws it again while Moving() (a 33 ms timer).
class Marquee {
public:
    // Draws `text` in `box` (centred or from its left) when it fits, else clipped to it at the scrolled place.
    void Draw(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box, D2D1_COLOR_F color, bool centred = true);
    // The last drawing did not fit and has not finished its pass.
    bool Moving() const { return moving; }
    // The title is no longer shown: the next drawing starts from the beginning.
    void Rest() {
        moving = false;
        shown.clear();
    }

private:
    std::wstring shown;
    float room = 0;
    ULONGLONG start = 0;
    bool moving = false;
};

}  // namespace otb
