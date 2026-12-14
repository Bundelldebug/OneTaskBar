#pragma once
#include <d2d1_1.h>

#include <functional>

#include "gfx/Surface.h"
#include "ui/FluidLook.h"

namespace otb {

// The Fluid UI's arrival for the small windows (menus, the volume bar, previews, popups): a bead of glass with the
// ring in it grows into the window's shape, carved on top where the ring rides, and the content comes up inside it. Outside the
// Fluid UI the window grows from 94 % and fades in (about a quarter of a second); with animations off it is simply drawn.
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
    static constexpr double kTotal = .5;
    D2D1_RECT_F Shape(const D2D1_RECT_F& box) const;
    float Grooved() const;  // how open the groove is, 0..1
    fluid_look::Sheet Outline(const D2D1_RECT_F& box, float radius) const;

    double Total() const { return plain ? kPlain : kTotal; }
    static constexpr double kPlain = .26;
    bool plain = false;  // the other UI versions' arrival: a short grow and fade
    mutable Surface* faded = nullptr;  // its glass is faded with the arrival and must be put back at the end
    double at = kTotal;
    std::function<void()> repaint;

    void DrawArrivalSheet(ID2D1DeviceContext*& context, auto& body, auto& sheet, float& head) const;
};

}  // namespace otb
