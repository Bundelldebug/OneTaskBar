#pragma once
#include <windows.h>

#include <memory>
#include <string>

namespace otb {

// Watches the default output device's volume and mute through Core Audio callbacks (no polling) and follows the
// default device when it changes. Changes are posted to a window as kVolumeMessage: wParam = volume 0..100,
// lParam = muted. A default-device change is posted as kDeviceMessage so the owner can call Rebind on its thread.
class AudioWatcher {
public:
    static constexpr UINT kVolumeMessage = WM_APP + 21;
    static constexpr UINT kDeviceMessage = WM_APP + 22;
    static bool CheckCache();

    explicit AudioWatcher(HWND target);
    ~AudioWatcher();
    void Rebind();
    // The current level, read directly (for the first presentation).
    bool Read(int& volume, bool& muted) const;
    // Sets the default output's level (0..100) and mute; the callback reports the change back.
    void SetVolume(int volume);
    void SetMuted(bool muted);
    // Friendly name cached on Rebind, on the owner's UI thread; no endpoint/property-store calls while painting.
    std::wstring DeviceName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    static void ExerciseCacheReader(auto& check, HWND& window);
};

}  // namespace otb
