#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "ui/FluidArrival.h"
#include "gfx/Surface.h"
#include "system/AudioWatcher.h"
#include "system/Brightness.h"
#include "ui/Motion.h"

namespace otb {

// C# HudWindow with ShellController.ShowHud / ReplaceNativeOsd: the volume and brightness bar at the bottom middle of
// the pointer's monitor, 286 x 60 (62 before UI 9.0), shown for 1.5 s and faded out in 145 ms. A volume change shows it;
// brightness only when a brightness key brought up Windows' bar (Replace).
class Hud {
public:
    Hud();
    ~Hud();
    Hud(const Hud&) = delete;
    Hud& operator=(const Hud&) = delete;

    // Quick settings is open: its own sliders show the change.
    std::function<bool()> busy;
    // The Dynamic Island shows volume itself while it is on.
    std::function<bool()> island;
    // The island takes the brightness level too; false while it cannot, and the bar shows it.
    std::function<bool(int percent)> islandLight;
    ULONGLONG islandLightAt = 0;  // when the island last showed the brightness

    // Windows' own bar is about to show: true when this one shows instead.
    bool Replace();
    void Show(bool brightness, int value, bool muted);
    HWND Handle() const { return surface.Handle(); }

private:
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Render(bool brightness, int value, bool muted);
    void Opacity(float value);
    void Dismiss();
    // The volume changed since it was last seen: shows the bar unless something else shows it.
    void Observe(int value, bool muted);

    Surface surface;
    std::unique_ptr<AudioWatcher> audio;
    std::unique_ptr<Brightness> light;
    // The panel brightness as Windows reports each change of it (no query).
    void Reported(int value);

    HPOWERNOTIFY brightnessNotify = nullptr;
    int reported = -1, legibility = 0;
    ULONGLONG reportedAt = 0, asked = 0;
    int volume = -1;
    bool silent = false, showingVolume = false, brightnessAsked = false;
    ULONGLONG shownVolumeAt = 0, switchedAt = 0;
    bool lastBrightness = false, lastMuted = false, plateDue = true;
    int lastValue = 0;
    Tween fade;
    FluidArrival arrival;  // the Fluid UI's entrance

    void PlaceHudOnScreen(bool& brightness, int& value, bool& muted, bool& visible);
};

}  // namespace otb
