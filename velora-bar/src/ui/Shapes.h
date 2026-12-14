#pragma once
#include "gfx/Graphics.h"

namespace otb {

// The squircle used across the island and panels: a rectangle whose corners follow a superellipse (exponent 5), so
// sides stay flat and turn late and tight. Same curve as the C# app's IslandSquircleShape. A lower exponent (2 is a
// circle's corner) turns earlier and rounder; the squircle island uses one.
Com<ID2D1PathGeometry> Squircle(const D2D1_RECT_F& bounds, float radius, double exponent = 5);

}  // namespace otb
