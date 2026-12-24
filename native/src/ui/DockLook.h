#pragma once
#include <windows.h>

#include <functional>

#include "core/Json.h"
#include "gfx/Graphics.h"

namespace otb {
class Surface;

// The user's own surfaces: C# DockAppearance (solid colour, picture or icons only), SurfaceMaterial (a tuned dock or
// Start tint) and PanelTint (panels in the dock's colour).
namespace dock_look {

enum Background { Glass = 0, Solid = 1, Picture = 2, IconsOnly = 3 };

// Reads settings.json's values (style::Reload).
void Reload(const Json& settings);
// DockAppearance.Mode.
int Mode();
// Whether the dock pieces keep the live blur behind them.
bool Blurred();
float Blur();
// Compact surfaces use the same dock backdrop and adaptive monochrome ink.
void ConfigureBackdrop(Surface& surface);
bool AdaptiveInkEnabled();
bool DefaultDarkInk();
bool SampleDarkInk(double sampled, bool known, bool dark);
// Mean luminance of a screen area, or -1 if unavailable. Read off the UI thread.
double SampleLuminance(RECT area);
// Runs screen luminance work on a single persistent low-priority worker so its DIB/DC stays warm.
void RunSample(std::function<void()> work);
void StopSampler();
D2D1_COLOR_F Ink(float dark, float alpha = 1.f);
// The chosen background or tuned tint of a dock piece; false when the piece keeps the ordinary glass.
bool PaintDock(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
// StartMaterialCustom: the Start menu's tuned tint; false when it keeps the panel glass.
bool PaintStart(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
// Custom blur radius, or -1 for the selected UI's default.
float StartBlur();
bool StartBlurred();
// PanelsUseDockColor: the panels' fill (a darkened dock colour); false when off.
bool PanelFill(bool dark, D2D1_COLOR_F& fill);

}  // namespace dock_look

}  // namespace otb
