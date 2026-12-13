#pragma once
#include <windows.h>

#include <memory>

namespace otb {

// The Wi-Fi and Bluetooth radios (Windows.Devices.Radios), as C# SystemServices.ToggleRadio uses them: present / on,
// and switching one on or off. The radio list and state changes arrive on system threads and are posted to the owner
// window as kRadioMessage; Read() returns the latest state on the owner's thread. Nothing polls.
class Radios {
public:
    static constexpr UINT kRadioMessage = WM_APP + 72;

    struct State {
        bool known = false;  // false until the radio list has been read
        bool bluetoothStateKnown = false; // Windows can report Unknown or fail a state read.
        bool wifiPresent = false, wifiOn = false, bluetoothPresent = false, bluetoothOn = false;
    };

    explicit Radios(HWND target,bool requestSwitchAccess=true);
    ~Radios();
    State Read() const;
    // Flips the radio (wifi when `wifi`, else Bluetooth). Windows may refuse; the state message tells.
    void Toggle(bool wifi);

    struct Shared;

private:
    std::shared_ptr<Shared> shared;

    static void CollectRadios(auto& result, auto& wifi, auto& bluetooth);
};

}  // namespace otb
