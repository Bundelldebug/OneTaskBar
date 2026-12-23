#pragma once
#include <optional>
#include <functional>

#include "core/Com.h"

#include "gfx/Surface.h"

namespace otb {

namespace fluid_look {
struct Sheet;
}

// The part of the dock a Fluid panel comes out of (C# MorphPlan).
struct Bud {
    enum class Attachment { Automatic, Top, Bottom };
    RECT source{};          // the part in screen pixels
    Attachment attachment = Attachment::Automatic;
    bool carried = false;   // the part is already taken (a page replacing quick settings)
    bool sheet = false;     // `source` is the panel being replaced: its sheet changes shape into the new one
    bool keepSourceWidth = true;  // a media output sheet may narrow while retaining the real source for its morph
    std::function<void(float)> take;  // 0..1: how far the dock has given the part up
    std::function<void()> release;    // the dock goes back to its own shape
};

// The Fluid UI's arrival (C# FluidBud): the panel's outline grows out of the dock part, or out of a drop on the bar's
// edge for a panel without one. The outline is its own click-through glass window under the panel; the panel shows only
// its content meanwhile and takes its own glass back when the outline has arrived.
class FluidUnfold {
public:
    // The arrival's timeline in seconds; closing walks it back from kBack in kCloseSeconds.
    static constexpr double kTotal = .46, kBack = .46, kCloseSeconds = .26;

    FluidUnfold();
    // `panel` in screen pixels; `bud` may be null (the drop). `legibility` as material::GlassPlate's level.
    void Begin(const RECT& panel, float radius, const Bud* bud, int legibility, float density = 1);
    // Draws one moment of the timeline and returns how far the part has been taken (0..1).
    float Frame(double at);
    void Hide();
    void Fade(float opacity);  // the whole outline
    // Custom LaunchBloomBlur: the live blurred backdrop under the sheet, or the tinted sheet alone.
    void Backdrop(bool on) { surface.SetBackdropHidden(!on); }
    // Drawn over each frame's glass, in the outline's own place (the opening lights).
    std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F&, float)> light;
    // A popup's arrival instead of a panel's: a drop buds out of the dock part, becomes an empty glass outline at the
    // popup's place and a bright front fills it white from the left.
    bool pill = false;
    // A UI9.5 source-sheet morph uses plain panel material, without the Fluid field/ring.
    bool plain = false, solid = false;
    D2D1_COLOR_F plainColour{};
    // The replaced panel's own solid surface, giving way to this one's.
    bool fromSolid = false;
    D2D1_COLOR_F fromColour{};
    // Shared-element search bar morph between Start Menu, All Apps and Search (screen pixels).
    bool hasSearchBar = false;
    RECT searchFrom{}, searchTo{};
    // The new panel's own field, drawn at the moving bar's place, so nothing changes when the panel takes it back.
    std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F&)> drawBar;
    // The replaced panel: the outline goes in under it, so the glass never blurs that panel's fading picture.
    HWND below = nullptr;
    float PillContent(double at) const;
    // The panel's ring (panel DIPs): where it starts, and, once the panel draws it itself (`ringTaken`), where it is
    // now and how much of it there is. The sheet is only carved where the ring is.
    D2D1_POINT_2F waitAt{}, ring{};
    bool ringTaken = false;
    bool ringHome = false;  // the ring shows up at its own place only, never in the drop leaving the dock
    float ringAmount = 1;
    // The last frame's outline cut for a layer whose own origin lies at the panel's top left.
    Com<ID2D1Geometry> Cut() const;
    // The outline of the last frame in the panel's own DIPs, and its corner.
    D2D1_RECT_F Shape() const { return drawnShape; }
    float Corner() const { return drawnCorner; }

private:
    float PillFrame(double at);
    Surface surface;
    Com<ID2D1PathGeometry> drawn;  // the last frame's outline, in the outline window
    D2D1_RECT_F panel{}, source{}, drawnShape{};
    D2D1_RECT_F searchStart{}, searchEnd{};
    float drawnCorner = 0;
    float radius = 0, edge = 0;  // edge: the bar's top, where the drop forms
    bool fromPart = false, fromSheet = false;
    int legibility = 0;

    void ApplyArrivalShape(double& at, D2D1_POINT_2F& home, D2D1_RECT_F& shape, float& corner, D2D1_POINT_2F& drop);
    void DrawArrivalSearchBar(ID2D1DeviceContext* context, double at);
    fluid_look::Sheet Grooved(const D2D1_RECT_F& shape, float corner, D2D1_POINT_2F ringAt, double at) const;
    float UpdatePanelShape(double& at);
    void DrawPlainSearchBar(ID2D1DeviceContext* context, double at, float k);
};

}  // namespace otb
