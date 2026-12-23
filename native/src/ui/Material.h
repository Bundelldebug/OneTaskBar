#pragma once
#include "gfx/Graphics.h"

namespace otb {

// The C# glass materials of the chosen UI version (style::Version), as this PC shows them (light system theme: the
// panels keep the dark material). Before 9.5 they are the classic black glass, flat cards and no rims.
namespace material {
// Before the drawing device goes.
void Release();

// PanelMaterial.Surface(dark, modern): rgb(18,23,32) at 30 % over the live blur, with GlassLens's .85 DIP rim
// (white 150 -> pale 53 -> clear -> shade 30, resting light (.32, .12)). The dock pieces and the launcher panels both
// use it. `radius` is clamped to half the shorter side. `level` is the Fluid UI's readability step (readability::Level):
// from 1 the glow gives way to the darker flat tint of LiquidGlass.Tint.
void GlassPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, bool edge = true, int level = 0);

// DockAppearance.Glass: the dock pieces. Dark as the panels' glass; in the light mode LightPanel's pale tint
// (#4DDEE7ED -> #4DC4D0D9 at .42 -> #4DD5E1E8) with the same lens rim. The Fluid UI keeps its own glass.
// The restrained white-to-clear contour in the supplied 9.5 glass references.
void GlassEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
void DockPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);

// Glass95.Card (Film): a card face lit at the top and shaded below, with the Glass95 rim (Edge(dark, lit = false)) at
// .65 DIP. Used for the C# Paint.Button cards with text (the "모든 앱  ›" pills).
void Card(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity = 1);

// The card face alone (QuickPanel.Card as a panel background, e.g. the phone pane).
void Film(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity = 1);

// The Glass95 rim alone (a button with its own face, or with none).
void Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity = 1);

// Glass95 light palette text colours: Text #F5F7FC, Muted #D1D9E7.
D2D1_COLOR_F Text(float alpha = 1);
D2D1_COLOR_F Muted(float alpha = 1);
// A faint face, line or hover mark: white on dark glass, the ink on the Fluid light field.
D2D1_COLOR_F Wash(float alpha);
// The face of a switched-on control and the glyph on it: white with dark ink, in the Fluid light mode black with white.
D2D1_COLOR_F OnFace(float alpha = 1);
D2D1_COLOR_F OnInk(float alpha = 1);

}  // namespace material

}  // namespace otb
