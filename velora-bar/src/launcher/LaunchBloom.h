#pragma once
#include <windows.h>

#include <functional>
#include <memory>

#include "launcher/FluidUnfold.h"
#include "shell/Pins.h"

namespace otb {

// The Fluid UI's way of opening an app from the dock: a drop leaves the icon, opens into a sheet carrying the app's
// picture and the ring where the window will be, and settles onto the window when it has come, fading off it.
// Click-through throughout; it only covers.
class LaunchBloom {
public:
    ~LaunchBloom();
    // `icon` in screen pixels; `minimized` is the window being restored (`restore` brings it back once the sheet is
    // half open), or null for a launch. False when this UI has no such arrival; nothing was done then.
    bool Open(const Pin& pin, const RECT& icon, HWND minimized, std::function<void()> restore);
    // --launch-test: the window the bloom is to settle on.
    void Expect(HWND window) { expected = window; }

private:
    enum class Phase { Rise, Wait, Settle };
    bool Step(double seconds);
    HWND Arrived() const;
    void Settle(HWND window);
    void Paint(ID2D1DeviceContext* context, const D2D1_RECT_F& box);
    void Stop();

    std::unique_ptr<FluidUnfold> unfold;
    Pin pin;
    std::function<void()> bringBack;
    HWND restoring = nullptr, before = nullptr, expected = nullptr;
    RECT icon{}, target{};
    Phase phase = Phase::Rise;
    double at = 0, whole = 0, looked = 0;
    };

}  // namespace otb
