#pragma once
#include <windows.h>

#include <d2d1_1.h>
#include <dwrite.h>

#include <string>
#include "core/Com.h"
#include "gfx/Sprite.h"
#include "gfx/Surface.h"

namespace otb {

// MarqueeTitle: a title wider than its slot rests 1.2 s, runs to its end at 25 DIPs a second, rests 1.2 s and runs
// back. On battery it makes one pass and stays at the start. The host draws it again while Moving() (gfx/FrameTimer).
class Marquee {
public:
    static bool CheckCache();
    // Draws `text` in `box` (centred or from its left) when it fits, else clipped to it at the scrolled place.
    void Draw(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box, D2D1_COLOR_F color, bool centred = true, float centreAt = -1);
    // The last drawing did not fit and has not finished its pass.
    bool Moving() const { return moving; }
    // How much of the title the last drawing left out before and after its place.
    float Before() const { return before; }
    float After() const { return after; }
    // The scrolling title of the last drawing as a picture that is only moved; it stands over the content of `host` from
    // then on and drawings leave it out. False when it does not scroll now.
    bool Step(Surface& host) { return Step(host, {}, false); }
    // The same for a title drawn at `spot` of the window, moving `within` the window's drawn layer.
    bool Step(Surface& host, const Surface::Spot& spot, bool within);
    bool Lifted() const { return picture.Shown(); }
    void Lower() { picture.Show(false); }
    // The title is no longer shown: the next drawing starts from the beginning.
    void Rest() {
        picture.Close();
        pictured = false;
        moving = false;
        shown.clear();
        layout.Reset();
        brush.Reset();
        device.Reset();
    }

private:
    std::wstring shown;
    float room = 0, before = 0, after = 0;
    double start = 0;
    bool moving = false;
    float height = 0, fontSize = 0, natural = 0;
    DWRITE_FONT_WEIGHT fontWeight = DWRITE_FONT_WEIGHT_NORMAL;
    bool centre = true;
    Com<IDWriteTextLayout> layout;
    Com<ID2D1SolidColorBrush> brush;
    Com<IUnknown> device;
    ULONGLONG powerChecked = 0;
    bool battery = false;
    Sprite picture;
    bool pictured = false;  // `picture` holds the title as last drawn
    D2D1_RECT_F place{}, pictureBox{};
    D2D1_COLOR_F ink{}, pictureInk{};
    float pictureScale = 0;
    Surface::Spot pictureSpot;
    // Where a title this much too wide stands now; sets `moving`.
    double Along(double distance);
    unsigned layouts = 0, brushes = 0;

    void DrawScrollingText(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, D2D1_COLOR_F& color, const double& distance,
        double& offset);
    static void ExerciseTitleCache(auto& check);
};

}  // namespace otb
