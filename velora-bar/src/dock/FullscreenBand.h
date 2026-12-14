#pragma once
#include <windows.h>

#include <functional>
#include <memory>

#include "gfx/Surface.h"

namespace otb {

// FullscreenBand (SafeAreaCurtain): while a browser or video player covers the screen, the top safe area is filled black
// and the status bar (or island) comes back only while the pointer is in it.
class FullscreenBand {
public:
    // The pointer came into the band (true) or left it for 450 ms (false): show or hide what lives there.
    std::function<void(bool revealed)> reveal;
    // True while something opened from the bar is still on screen, so the bar stays.
    std::function<bool()> hold;
    // A browser or video player (games keep the whole screen).
    static bool Friendly(HWND window);
    // The band on the monitor of `over`; `height` in DIPs. `pinned` (the top bar without the island) keeps the bar on
    // the band instead of waiting for the pointer.
    void Show(HWND over, float height, bool pinned);
    void Hide();
    bool Active() const { return active; }

private:
    void Watch();
    std::unique_ptr<Surface> curtain;
    RECT band{};
    bool active = false, revealed = false, pinned = false;
    ULONGLONG leftAt = 0;

    void AnimateCurtain();
    void CreateCurtain();
};

}  // namespace otb
