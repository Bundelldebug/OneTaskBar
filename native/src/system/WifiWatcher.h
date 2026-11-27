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
