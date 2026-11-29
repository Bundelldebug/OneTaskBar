#pragma once
#include <functional>

#include "gfx/Surface.h"

namespace otb {

// The part of the dock a Fluid panel comes out of (C# MorphPlan).
struct Bud {
    RECT source{};          // the part in screen pixels
    bool neck = false;      // a neck holds the outline to the part while it leaves it
    bool carried = false;   // the part is already taken (a page replacing quick settings)
    std::function<void(float)> take;  // 0..1: how far the dock has given the part up
    std::function<void()> release;    // the dock goes back to its own shape
};

// The Fluid UI's arrival (C# FluidBud): the panel's outline grows out of the dock part, or out of a drop on the bar's
// edge for a panel without one. The outline is its own click-through glass window under the panel; the panel shows only
// its content meanwhile and takes its own glass back when the outline has arrived.
class FluidUnfold {
public:
    // The arrival's timeline in seconds; closing walks it back from kBack in kCloseSeconds.
    static constexpr double kTotal = .62, kBack = .54, kCloseSeconds = .34;

    FluidUnfold();
    // `panel` in screen pixels; `bud` may be null (the drop). `legibility` as material::GlassPlate's level.
    void Begin(const RECT& panel, float radius, const Bud* bud, int legibility);
    // Draws one moment of the timeline and returns how far the part has been taken (0..1).
    float Frame(double at);
    void Hide();
    // Drawn over each frame's glass, in the outline's own place (the opening lights).
    std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F&, float)> light;
    // How much of a popup's content shows at `at` (it fades; panels use the wavefront below).
    static float Content(double at);
    // C# FluidBud's wavefront at `at`: -1 while the content is still hidden, then 0..1 as the picture comes in from the
    // bar's side.
    float Wave(double at) const;
    // The outline of the last frame in the panel's own DIPs, and its corner.
    D2D1_RECT_F Shape() const { return drawnShape; }
    float Corner() const { return drawnCorner; }

private:
    Surface surface;
    D2D1_RECT_F panel{}, source{}, drawnShape{};
    float drawnCorner = 0;
    float radius = 0, edge = 0;  // edge: the bar's top, where the drop forms
    bool fromPart = false, neck = false;
    int legibility = 0;
};

}  // namespace otb
