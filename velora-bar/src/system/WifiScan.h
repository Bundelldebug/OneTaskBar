#pragma once
#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace otb {

// The Wi-Fi network list of the quick settings Wi-Fi page (C# Native.ScanWifi / ReadWifiNetworks / ConnectWifi).
// Both calls block; run them on a worker thread.
struct WifiNetwork {
    std::wstring name, profile;  // profile: the saved Windows profile, empty for a new network
    std::string ssid;            // raw SSID bytes
    int signal = 0, authentication = 0, generation = 0;
    bool secure = false, connected = false;
    GUID adapter{};
};

struct WifiSnapshot {
    std::vector<WifiNetwork> networks;  // one per name, the connected first, then by signal
    std::wstring notice;                // set when the scan did not complete (or there is no adapter)
};

// Asks every adapter to scan, waits for the scans (at most 4.5 s, or until `cancel`) and reads the list.
WifiSnapshot ScanWifi(const std::atomic<bool>& cancel);
// Connects (with a new profile made from `password` when the network has none), or disconnects a connected one.
// Returns an error message, empty when Windows accepted the request.
std::wstring ConnectWifi(const WifiNetwork& network, const std::wstring& password);

}  // namespace otb
