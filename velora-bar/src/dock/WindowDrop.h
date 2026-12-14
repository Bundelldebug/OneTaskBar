#pragma once
#include <windows.h>

#include <memory>
#include <string>

#include "gfx/Surface.h"
#include "shell/Pins.h"

namespace otb {

// DockWindowDrop (WindowDropLayout, WindowDropPreview, WindowPlacement): a dock app dragged away from the dock opens
// its window on the left or right half of that monitor, or as a centred popup.
struct WindowDropPlan {
    enum Kind { None, Left, Right, Popup, Cancel };
    Kind kind = None;
    RECT work{}, bounds{};  // screen pixels
    float scale = 1;
    bool Valid() const { return kind == Left || kind == Right || kind == Popup; }
    RECT OtherHalf() const;
    // The plan under `point`; `previous` gives the edges a little hysteresis.
    static WindowDropPlan At(POINT point, Kind previous);
};

// Where the window would go, and the "취소 · Esc" strip at the bottom (dropping there does nothing).
class WindowDropPreview {
public:
    void Update(const WindowDropPlan& plan, const Pin& pin);
    void Hide();

private:
    std::unique_ptr<Surface> area, hint;
    WindowDropPlan::Kind shown = WindowDropPlan::None;
    RECT shownBounds{};
    bool areaVisible = false, hintVisible = false;

    void PlanDropArea(auto& plan, auto& pin, float& scale);
};

// A resizable window (the only kind that can be placed).
bool CanArrangeWindow(HWND window);
// Moves `window` so that its visible frame fills `visible` (restoring it first), gliding there over 180 ms.
void ArrangeWindowTo(HWND window, const RECT& visible);

}  // namespace otb
