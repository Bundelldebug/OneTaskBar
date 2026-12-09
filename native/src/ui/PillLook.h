#pragma once
#include <d2d1_1.h>

// Oriel's look for live activities (tryoriel.app): a dark capsule with a soft glow of the activity's colour round its
// edge, and what has passed of a countdown running along the outline instead of a ring round the icon.
namespace otb::pill_look {

// The look is on (the "LivePill" setting, on unless turned off); read again by Reload after the settings change.
bool On();
void Reload();
// A soft glow of `colour` round the outside of a rounded box, then a thin rim of it, brighter at the top.
void Halo(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour, float strength = 1);
// `progress` (0..1) of the outline in `colour`, clockwise from the top middle, over a faint track.
void EdgeProgress(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double progress, D2D1_COLOR_F colour,
                  float width = 2);
// A small ring that empties as time runs out (`left` 1 full, 0 gone), the sign-in code's countdown.
void Countdown(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, double left, D2D1_COLOR_F colour);

}  // namespace otb::pill_look
