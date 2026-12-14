#pragma once
#include <string>

#include "gfx/Graphics.h"

namespace otb {

// Optional film tones when the dock is explicitly themed independently of the panel.
struct SliderTone { D2D1_COLOR_F track, fill, ink, onInk; };
// PillSlider.DrawGlass (UI 9.5): the card film capsule, a white fill from the left to `value` (0..100), the soft glass
// optics (a shade at the bottom and the .65 rim) and, when `glyph` is set, its icon at the left end (44 % of the
// height) in Text over the track and #35413B over the fill. Used by the quick settings sliders and the output page.
// The UI 8.5 PillSlider (QuickWindow, Light and DarkTrack): a #26000000 track edged #288B9692 with a capsule fill.
// `output`: the sound output's name; its catalog/package icon stays with a slash when glyph is "mute".
// Built-in/unknown speaker outputs retain the original volume/mute glyph.
void DrawClassicSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, const std::wstring& output = {});
// `optics` false (the volume HUD, C# GlassStandalone): without the shade and rim, the panel behind has its own edge.
// `vertical` (a quick settings slider resized to one column) fills from the bottom, its icon at the bottom end.
void DrawGlassSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, bool optics = true, bool vertical = false,
                     const std::wstring& output = {}, const SliderTone* tone = nullptr, bool allowNumber = true);

}  // namespace otb
