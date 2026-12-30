#pragma once
#include <functional>

#include "gfx/Graphics.h"
#include "gfx/WinComp.h"

namespace otb {
class Surface;

// A small picture over a window's content that is drawn once and then only moved. Handing a new picture to the desktop
// compositor costs several times what a new place costs, so what moves for minutes (the media wave, a running title, the
// bar under a busy app) goes this way, a step for every frame of the display.
// Everything is in the window's device pixels.
class Sprite {
public:
    ~Sprite();
    Sprite() = default;
    Sprite(const Sprite&) = delete;
    Sprite& operator=(const Sprite&) = delete;

    // `pictures` pictures of this size, over the content of `host` or `within` it (moving and fading with it); false when
    // they cannot be made. Unchanged: kept.
    bool Make(Surface& host, int width, int height, int pictures = 1, bool within = false);
    bool Made() const { return bool(parent); }
    // Draws into `part` of one of them; the context works in the window's DIPs with (0, 0) at that picture's corner.
    void Draw(int picture, const RECT& part, const std::function<void(ID2D1DeviceContext*)>& draw);
    // Only what is inside `box` shows, further cut to `within` (in the window's pixels) when there is one.
    void Window(const RECT& box, ID2D1Geometry* within = nullptr);
    // Where one of the pictures stands inside that box.
    void Move(int picture, float x, float y);
    // Turned about the point (x, y) of that picture.
    void Turn(int picture, float degrees, float x, float y);
    void Show(bool visible);
    bool Shown() const { return shown; }
    void Close();

private:
    static constexpr int kMost = 3;
    Com<wc::C::IContainerVisual> parent, frame;
    Com<wc::C::ISpriteVisual> visuals[kMost];
    Com<wc::C::ICompositionDrawingSurface> surfaces[kMost];
    int width = 0, height = 0, count = 0;
    float scale = 1;
    bool shown = false;
};

}  // namespace otb
