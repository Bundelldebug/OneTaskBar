#pragma once
#include <d2d1_1.h>

#include <functional>

#include "gfx/Surface.h"

namespace otb {

// The Fluid UI's arrival for the small windows (menus, the volume bar, previews, popups): a bead of glass with the
// ring in it grows into the window's shape, then a light runs across it and the content comes in behind. Outside the
// Fluid UI, and with animations off, everything is simply drawn as it is.
class FluidArrival {
public:
    FluidArrival() = default;
    ~FluidArrival() { Stop(); }
    FluidArrival(const FluidArrival&) = delete;
    FluidArrival& operator=(const FluidArrival&) = delete;

    // Starts the arrival; `paint` draws the window again and is called on every frame of it. The caller paints the
    // first frame itself.
    void Begin(std::function<void()> paint);
    void Stop();
    bool Running() const;
    // How far the content has come in, 0..1 (for what is not drawn by us, such as window thumbnails).
    float Head() const;
    // This frame's glass: the live blur's shape and the plate.
    void Glass(Surface& surface, const D2D1_RECT_F& box, float radius, int legibility) const;
    // This frame's content: `body` draws the whole of it.
    void Content(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, const std::function<void()>& body) const;

private:
    static constexpr double kTotal = .7;
    D2D1_RECT_F Shape(const D2D1_RECT_F& box) const;

    double at = kTotal;
    std::function<void()> repaint;
};

}  // namespace otb
