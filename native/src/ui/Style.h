#pragma once

namespace otb {

// The interface the C# settings choose (PreferenceData): UIVersion 85, 90, 95 or 100 (Fluid) and Animations.
namespace style {

// Reads settings.json again (at start, before a panel opens and after a change).
void Reload();
int Version();
// Glass95.Enabled: UI 9.5 or later.
bool Glass95();
bool Fluid();
// SliderValueNumbers: the level written on the volume and brightness sliders.
bool ValueNumbers();
// DockSizing.Zoom (DockScalePercent 60..140) and the band the dock takes (DockSizing.Reserved, DIPs).
float DockZoom();
// The Dex desktop style (DexDesktop with UI 9.5 or later): a 42 DIP bar across the bottom.
inline bool dexStyle = false;
inline float DockReserved() { return (dexStyle ? 42 : 68) * DockZoom(); }
// Motion.Enabled: the Animations switch.
bool Animations();

}  // namespace style

}  // namespace otb
