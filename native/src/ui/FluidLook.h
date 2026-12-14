#pragma once
#include <d2d1_1.h>

#include <functional>

#include "core/Com.h"
#include "ui/Style.h"

namespace otb {

// The Fluid UI's design language, read from the One UI Fluid film: soft fields of colour, a ring of white, peach and
// lavender light, glass "ghost" outlines that a bright front fills from the left, and white pills for what arrives.
namespace fluid_look {

// A card on the field, a white pill and the words on that pill.
D2D1_COLOR_F Card(float alpha = 1);
D2D1_COLOR_F Pill(float alpha = 1);
D2D1_COLOR_F Ink(float alpha = 1);
D2D1_COLOR_F Faded(float alpha = 1);

// Spatial AR frosted glass pill with inner mist and directional luminous rim (Red Dot Fluid AI Design System).
void SpatialPill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity = 1);
// Radiant crown glow cast into a sheet from an AI orb resting in a concave notch.
void CrownGlow(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, D2D1_POINT_2F notch, float opacity = 1);

// How solid the field lies over the live blur of the screen: see-through, and more solid as `level` (readability) says
// what lies behind works against the words.
inline float FieldAlpha(int level) {
    float alpha = (style::Day() ? .42f : .34f) + .12f * float(level < 0 ? 0 : level);
    return alpha > .86f ? .86f : alpha;
}
// The field behind everything: slate teal, plum and ember in soft pools, laid over `panel`; `shape` (or the rounded
// `area`) is the part of it to fill.
void Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, ID2D1Geometry* shape, float alpha = 1);
void Field(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, const D2D1_RECT_F& area, float radius, float alpha = 1);
// The field's slant alone, for pieces drawn with one brush (necks and flares).
Com<ID2D1LinearGradientBrush> FieldBrush(ID2D1DeviceContext* context, const D2D1_RECT_F& panel, float alpha = 1);
// The liquid thread between two pieces coming apart: `thickness` 0 once it has parted.
void Thread(ID2D1DeviceContext* context, const D2D1_RECT_F& from, const D2D1_RECT_F& to, bool across, float thickness, float opacity);
// The iridescent rim of a pill or panel; `turn` is how far (in turns) the colours have gone round.
void Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float thickness, float turn, float opacity = 1);
// The ring that stands for work in progress.
void Orb(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float radius, float turn, float opacity = 1);
// The ring becoming the outline of a finished element: from the circle at `centre` to `box` as `grown` goes 0..1 (a
// spring, may pass 1), `time` the same without the spring. With `hide`, what lies in `box` outside the outline is
// cleared from the content (the plate shows), so the element shows from inside the outline as it grows.
void Morph(ID2D1DeviceContext* context, D2D1_POINT_2F centre, float ring, const D2D1_RECT_F& box, float corner, float grown, float time, float turn,
           bool hide, float opacity = 1);
// Clears the content drawn so far inside `area`, back to the plate beneath it.
void Hollow(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float radius);
// The film's membrane: a sheet with rounded shoulders that can flare into the edge it rises from, and carry a groove in
// its top edge. A short narrow one with a wide flare is the bell the ring first rises in.
struct Sheet {
    D2D1_RECT_F box{};
    float corner = 0;
    int edge = 0;      // which edge the groove is in: 0 top, 1 left, 2 right, 3 bottom
    float depth = 0;   // how deep it is; 0 without one
    float at = 0;      // where along that edge its middle is
    float wide = 64;
};
Com<ID2D1PathGeometry> Membrane(ID2D1DeviceContext* context, const Sheet& sheet);
// An empty glass outline waiting to be filled.
void Ghost(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity = 1);
// The white face filling `box` from the left as `head` goes 0..1, with the soft light at its front.
void Wipe(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head);
// A band of light running along `box` from the left (`head` 0..1), over what it leaves behind.
void Sweep(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float head);
// A row arriving `seconds` after its turn began: ghost, then the front, then `body` (which draws the finished row,
// its own face included).
void Arrive(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, double seconds, const std::function<void()>& body);
// A row of words on the membrane coming in from the left behind a soft edge.
void Reveal(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float head, const std::function<void()>& body);
// A text field arriving `seconds` into its panel's arrival: the part of `box` it covers, an upright capsule first and
// then the whole of it.
D2D1_RECT_F Typing(const D2D1_RECT_F& box, double seconds);
// How long Arrive takes.
constexpr double kArriveSeconds = .48;

}  // namespace fluid_look

}  // namespace otb
