#pragma once
#include "gfx/Graphics.h"

namespace otb {

// The C# BatteryPill at rest: a capsule of #667B8581 filled from the left to the level in #FF19221E (#FFB92835 at
// 20 % or less on battery), the level in white semibold at 61 % of the height with a bolt (53 %) in front of it while
// the charger is connected. The dock draws it at 52 x 23, quick settings at 62 x 25.
// BatteryAnimation (a charger was connected): the capsule grows leftward to 164 x 32 and purple, cyan and blue run
// through its fill. `morph` is how far it has grown, `phase` the colours' 1.6 s cycle, `reveal` the fill sweeping in.
struct BatteryCharge {
    float morph = 0, phase = 0, reveal = 1;
    float expandedWidth = 164, expandedHeight = 32;
};
void DrawBatteryPill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int level, bool connected, const BatteryCharge* charge = nullptr);
// The animation `seconds` after the charger was connected; false once it is over (3.85 s).
bool ChargeAt(double seconds, BatteryCharge& charge);

// The battery level (-1 without a battery) and whether the charger is connected.
int BatteryLevel(bool& connected);

// PowerDisplay: on a PC without a battery the capsule shows the watts the owner typed in (DesktopPowerWatts, 0 = none).
// It is not a measurement.
inline int desktopWatts = 0;

}  // namespace otb
