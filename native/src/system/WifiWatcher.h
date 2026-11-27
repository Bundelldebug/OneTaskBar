#pragma once
#include <windows.h>

#include <string>

namespace otb {

// The Wi-Fi connection of the first wireless interface: connected or not, signal quality 0..100 and the network name.
// WLAN notifications (connection changes, signal changes) arrive on a system thread and are posted to a window as
// kWifiMessage; the owner then calls Read on its own thread. Nothing polls.
class WifiWatcher {
public:
    static constexpr UINT kWifiMessage = WM_APP + 23;
    struct State {
        bool present = false, connected = false;
        int quality = 0;
        // Wi-Fi 4..7 from the PHY type as the C# WifiLink.GenerationFor, 0 when unknown (no badge).
        int generation = 0;
        // Byte counters of the interface, -1 when unknown; the dock compares two reads for the traffic arrows.
        long long sent = -1, received = -1;
        std::wstring network;
    };

    explicit WifiWatcher(HWND target);
    ~WifiWatcher();
    State Read() const;

private:
    static void WINAPI Notify(void* data, void* context);
    HANDLE client = nullptr;
    HWND target;
};

}  // namespace otb
