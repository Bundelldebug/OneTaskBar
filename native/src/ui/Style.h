#pragma once
#include <windows.h>

namespace otb {

// The interface the C# settings choose (PreferenceData): UIVersion 85, 90, 95 or 100 (Fluid) and Animations.
namespace style {

// Reads settings.json again (at start, before a panel opens and after a change).
void Reload();
int Version();
// Glass95.Enabled: UI 9.5 or later.
bool Glass95();
bool Fluid();
// Custom FluidMotion setting: the Fluid UI's own movements (panels unfolding from a ring, element arrivals, the media
// capsule's pour, app arrivals). 0 follows the UI, 1 always (also on the earlier UIs), 2 never.
bool FluidMotion();
inline int fluidMotionMode = 0;
// Custom FluidMotionSpeed (50–200 %): how fast the Fluid movements run; their elapsed time is multiplied by this.
inline double fluidPace = 1;
inline double FluidPace() { return fluidPace; }
// The Fluid UI's light mode (pale field, dark words); its dark mode is the same design on the deep field.
bool Day();
// SliderValueNumbers: the level written on the volume and brightness sliders.
bool ValueNumbers();
// LiquidGlass.Radius and Boost: the blur (pixels) and saturation lift of the liquid or Fluid glass over the live
// backdrop, a little lighter on the dock; false for plain glass.
bool LiquidBackdrop(bool dock, float& blur, float& saturation);
// DockSizing.Zoom (DockScalePercent 60..140) and the band the dock takes (DockSizing.Reserved, DIPs).
float DockZoom();
// Checks: the dock drawn so large that the screen is as wide as a smaller one, until the next Reload.
void ProbeDockZoom(float zoom);
// The Dex desktop style (DexDesktop with UI 9.5 or later): a 42 DIP bar across the bottom.
inline bool dexStyle = false;
inline bool companionBar = false;  // bottom dock stays primary; its saved legacy edge/layout is untouched
// How far (DIPs) the dock stands above the screen's edge: a preview dock that leaves Windows' taskbar sits on top of
// it, and panels have to open above it there too.
inline float dockLift = 0;
// DockEdge: 0 left, 1 top, 2 right, 3 bottom (the Dex bar is always at the bottom).
// At the top it stands `dockInset` DIPs lower, below the top status bar
// or the Dynamic Island.
inline int dockEdge = 3;
inline float dockInset = 0;
inline bool DexLowerBar() { return dexStyle || companionBar; } // bottom presentation only; never changes the selected upper shell.
inline bool DockAtTop() { return dockEdge == 1; }
inline bool DockVertical() { return dockEdge == 0 || dockEdge == 2; }
inline bool dockAlignLeft = false;
inline bool DockBottomLeft() { return dockAlignLeft && dockEdge == 3 && !DexLowerBar(); }
// The band between the dock's screen edge and its far side, and the part of it at the foot of the screen.
// DockSpacing above and below the 44 bar (12 gives the original 68).
inline float dockSpacing = 12;
// The dock's pill is this thick (DIPs), and at a side it stands this far from the screen's edge and from the windows.
inline constexpr float kDockThickness = 44, kSideDockMargin = 12;
inline float DockReserved() { return (DexLowerBar() ? 42 : kDockThickness + 2 * dockSpacing) * DockZoom() + dockLift + (DockAtTop() ? dockInset : 0); }
inline float DockBelow() { return dockEdge == 3 ? DockReserved() : 0.f; }
// DockMonitor: the monitor the dock and its panels are on; the primary one when unset or not connected.
HMONITOR DockMonitor();
// Panels follow the dock the user last pressed; the configured dock monitor stays independent.
HMONITOR PanelMonitor();
void UsePanelMonitor(HMONITOR monitor);
// Motion.Enabled: the Animations switch.
bool Animations();
// How fast the Fluid UI moves (its settings page, 50-200 %); 1 outside it. Multiplies the time its animations see.
double Pace();
// AppTheme.Dark: the dark colour mode (UITheme 2, or 0 with Windows' apps in dark mode).
bool Dark();
// AppTheme.DockDark: the dock's own choice (SeparateDockTheme and DockTheme), else the panels'.
bool DockDark();
// Plain black faces with white lines: Windows' contrast themes, or the app's own switch (HighContrast).
bool Contrast();
// Performance.Light: decorative work left out (LightEffects, or a PC with four or fewer processors or 6 GB or less).
bool Light();
// Whether this UI can opt into a live panel backdrop without overriding the user's blur/light-effects switches.
bool PanelBackdrop();

}  // namespace style

}  // namespace otb
