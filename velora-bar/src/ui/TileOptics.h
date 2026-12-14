#pragma once
#include <d2d1_1.h>

namespace otb {

// The extra light of a Fluid quick panel tile (QuickWidgetFrame): GlassTileShadow under it, and over its face the
// GlassOptics of a GlassTileBorder (dark, strong, with the liquid bezel the Fluid UI switches on).
namespace optics {

void TileShadow(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
void Tile(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
// GlassOptics.LiquidEdge: the lens bezel of the liquid and Fluid glass (soft rings, glint, lip and rim), also drawn
// by GlassLens around whole panels and the dock.
void LiquidEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);

// GlassLens's two lights on a window that has just opened, `seconds` after it showed: the highlight that runs once
// around the rim of liquid glass, and the Fluid glow that blooms where the panel grew from (`across` 0..1 along the
// bottom) and drains again.
constexpr double kPulseSeconds = .72, kFlareSeconds = .52;
void Pulse(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double seconds);
void Flare(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float across, double seconds);

}  // namespace optics

}  // namespace otb
