#pragma once
#include "gfx/Graphics.h"

namespace otb::gradient {

// The colours of a gradient as the graphics device keeps them. Making them uploads a small texture, which cost more than
// everything else a panel draws while its elements arrive, so the same colours are made once and used again. The brush
// around them, with its place, stays the caller's. Null when they cannot be made.
Com<ID2D1GradientStopCollection> Stops(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count);

// Lets them go (the device is being released).
void Release();

// For the checks: how many were made so far.
unsigned Made();

}  // namespace otb::gradient
