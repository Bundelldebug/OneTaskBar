#pragma once
#include <d2d1_1.h>

#include <functional>

namespace otb::blur_in {

// The way content comes and goes in Oriel's pill (read frame by frame from its videos): words and pictures sharpen out
// of a blur as they arrive, and blur away as they leave, in about a fifth of a second. `area` is where `draw` paints, in
// the context's current units; `sigma` is the blur in those units (0 draws straight through, with no extra cost).
// The content is drawn once into a side bitmap of the same device and laid back with Direct2D's Gaussian blur, so
// layers pushed on `context` (clips, opacity) still apply.
void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float sigma, const std::function<void(ID2D1DeviceContext*)>& draw);

// Lets the side bitmap go (the device is being released).
void Release();

}  // namespace otb::blur_in
