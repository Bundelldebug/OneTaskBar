#pragma once
#include <functional>
#include <vector>

#include "gfx/Graphics.h"

namespace otb {
class Surface;

// A small picture over a window at rest that is drawn once and then only moved or turned, for minutes and with every
// frame of the display: the light along an answering assistant's chip, a turning record, the bar under a busy app.
// Like a Sprite, but handed to the desktop compositor through DirectComposition itself. Windows.UI.Composition takes
// about four times the work to pass on the same new place. The two reach the screen separately, so this is only for
// windows whose own picture stands still meanwhile; what moves or fades with its window is a Sprite.
// Everything is in the window's device pixels.
class MovingPicture {
public:
    MovingPicture() = default;
    ~MovingPicture() { Close(); }
    MovingPicture(const MovingPicture&) = delete;
    MovingPicture& operator=(const MovingPicture&) = delete;

    // A picture of this size over everything in `host`; false when it cannot be made. Unchanged: kept.
    bool Make(Surface& host, int width, int height);
    bool Made() const { return bool(frame); }
    // Draws all of it; the context works in the window's DIPs with (0, 0) at the picture's corner.
    void Draw(const std::function<void(ID2D1DeviceContext*)>& draw);
    // Only what is inside `box` shows, cut to `within` with round corners when there is one.
    void Window(const RECT& box);
    void Window(const RECT& box, const D2D1_RECT_F& within, float radius);
    // Where the picture stands inside that box.
    void Move(float x, float y);
    // Turned about the point (x, y) of the picture.
    void Turn(float degrees, float x, float y);
    // The window stops or starts drawing the part itself in the same go, before or after the call.
    void Show();
    void Hide();
    void Close();

private:
    struct Handing {
        Com<IDCompositionVisual2> parent, frame;
        bool on = false;
    };
    static LRESULT CALLBACK HandOver(HWND window, UINT message, WPARAM w, LPARAM l);
    static void Commit();
    void Queue(bool on);

    static std::vector<Handing> waiting;

    Com<IDCompositionVisual2> parent, frame, visual;
    Com<IDCompositionSurface> surface;
    int width = 0, height = 0;
    float scale = 1, atX = 0, atY = 0, turned = 0;
    bool shown = false;
};

}  // namespace otb
