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
// The Fluid UI's light mode (pale field, dark words); its dark mode is the same design on the deep field.
bool Day();
// SliderValueNumbers: the level written on the volume and brightness sliders.
bool ValueNumbers();
// LiquidGlass.Radius and Boost: the blur (pixels) and saturation lift of the liquid or Fluid glass over the live
// backdrop, a little lighter on the dock; false for plain glass.
bool LiquidBackdrop(bool dock, float& blur, float& saturation);
// DockSizing.Zoom (DockScalePercent 60..140) and the band the dock takes (DockSizing.Reserved, DIPs).
float DockZoom();
// The Dex desktop style (DexDesktop with UI 9.5 or later): a 42 DIP bar across the bottom.
inline bool dexStyle = false;
// How far (DIPs) the dock stands above the screen's edge: a preview dock that leaves Windows' taskbar sits on top of
// it, and panels have to open above it there too.
inline float dockLift = 0;
inline float DockReserved() { return (dexStyle ? 42 : 68) * DockZoom() + dockLift; }
// Motion.Enabled: the Animations switch.
bool Animations();
// AppTheme.Dark: the dark colour mode (UITheme 2, or 0 with Windows' apps in dark mode).
bool Dark();
// AppTheme.DockDark: the dock's own choice (SeparateDockTheme and DockTheme), else the panels'.
bool DockDark();
// Performance.Light: decorative work left out (LightEffects, or a PC with four or fewer processors or 6 GB or less).
bool Light();

}  // namespace style

}  // namespace otb
