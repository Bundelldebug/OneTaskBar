#pragma once
#include <functional>
#include <map>
#include <vector>

#include "gfx/Surface.h"
#include "ui/Motion.h"

namespace otb {

// What the C# launcher panels (Start, all apps, search) share: a glass window placed by LauncherPlacement.Fit above the
// dock, opened and closed with LauncherMotion (the glass is there at once; the content rises 7 DIP from .985 and fades
// in from 15 % over 280 / 200 ms, and sinks back out in 160 ms), Motion.Button on its buttons, dismissal by a press
// outside, by losing activation or by Escape.
class LauncherPanel {
public:
    LauncherPanel(const wchar_t* title, float radius);
    virtual ~LauncherPanel();

    void Toggle();
    void Open();
    void Close();
    // Gone at once, without the closing motion (another launcher panel takes its place).
    void HideNow();
    bool Visible() const { return surface.Visible() && !closing; }
    HWND Handle() const { return surface.Handle(); }
    // Points the owner treats as its own (the dock button that opens it), so pressing them does not count as outside.
    void SetOwnedArea(std::function<bool(POINT)> owned) { ownedArea = std::move(owned); }

protected:
    static constexpr int kNone = -1;

    // Called before opening: read what the panel shows.
    virtual void Load() {}
    // The preferred size in DIPs; Place clamps it to the work area.
    virtual D2D1_SIZE_F Preferred() = 0;
    // Draws the content over the glass. Buttons go through Press so they react to the pointer.
    virtual void Content(ID2D1DeviceContext* context) = 0;
    // A button was clicked.
    virtual void Pressed(int id) = 0;
    virtual bool Enabled(int) const { return true; }
    // Ids that take clicks but have no Motion.Button (a text field).
    virtual bool Plain(int) const { return false; }
    // Escape: return true when the panel used it for something else than closing.
    virtual bool Back() { return false; }
    virtual void Wheel(int) {}
    virtual bool Extra(UINT, WPARAM, LPARAM, LRESULT&) { return false; }

    void Render();
    // A button: registered for hit testing and drawn with its Motion.Button scale and opacity.
    void Press(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body);
    // A plain hit area (no motion).
    void Spot(int id, const D2D1_RECT_F& rect) { spots.push_back(SpotRect{rect, id}); }
    void ResetPresses() { presses.clear(); hover = down = kNone; }

    Surface surface;
    float width = 0, height = 0, radius;

private:
    struct SpotRect {
        D2D1_RECT_F rect;
        int id;
    };
    void Place();
    void Animate();
    int HitTest(float x, float y) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    std::vector<SpotRect> spots;
    std::map<int, ButtonPress> presses;
    int hover = kNone, down = kNone;
    bool tracking = false, closing = false;
    Tween opacity, scale, shift;
    HHOOK outside = nullptr;
    std::function<bool(POINT)> ownedArea;
};

}  // namespace otb
