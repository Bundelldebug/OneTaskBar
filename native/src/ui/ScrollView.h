#pragma once
#include <d2d1_1.h>

#include "core/Com.h"

namespace otb {

// A vertically scrolled area as the C# SmoothScrollViewer shows it: the content feathers over 18 DIP (at most a tenth
// of the view) at an edge that has more beyond it (ScrollEdges), and a plain thumb is drawn when the viewer shows its
// bar. The owner keeps the offset; Pointer moves it while the thumb is dragged.
class ScrollView {
public:
    // The bar's width in DIPs: 0 hidden, 17 where C# leaves the system width (the style's 4 is below its minimum),
    // 4 where the window sets it.
    explicit ScrollView(float bar = 0) : bar(bar) {}
    void Bar(float width) { bar = width; }

    // The width the bar takes from the content: C# narrows the viewport only while there is something to scroll.
    float Taken(float viewHeight, float contentHeight) const { return contentHeight - viewHeight > 1 ? bar : 0; }

    // Clips (and feathers) what is drawn until End.
    void Begin(ID2D1DeviceContext* context, const D2D1_RECT_F& view, float offset, float contentHeight);
    // Ends the clip and draws the thumb at the right edge of the view.
    void End(ID2D1DeviceContext* context);
    // Nothing of `box` is cut or faded by the edges of the view.
    bool Whole(const D2D1_RECT_F& box) const;

    // Pointer messages in the view's coordinates; true when the thumb took it. `offset` receives the dragged place.
    bool Pointer(UINT message, float x, float y, float& offset);
    bool Dragging() const { return dragging; }

private:
    float Feather() const;  // DIPs over which an edge with more behind it fades
    float bar;
    D2D1_RECT_F view{}, thumb{};
    float offset = 0, range = 0, track = 0, grab = 0;
    bool layered = false, dragging = false;
};

}  // namespace otb
