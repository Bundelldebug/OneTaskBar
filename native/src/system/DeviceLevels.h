#pragma once
#include <string>
#include <vector>

namespace otb {

// C# TileDevices.Connected, for the battery widgets: the connected Bluetooth devices that report a battery level to
// Windows (DEVPKEY_Bluetooth_Battery on their BTHENUM / BTHLE device nodes, matched to the device by name as
// BudsDeviceData.Battery does when it has no container). Connection comes from the Win32 Bluetooth API, so devices
// connected over Bluetooth LE only are not listed; the Galaxy Wearable app's own battery reports are not read.
struct DeviceLevel {
    std::wstring name;
    const char* icon = "bluetooth";
    bool buds = false;
    int level = 0;
};

std::vector<DeviceLevel> ConnectedLevels();
// BluetoothDeviceView.ConnectedCaption for the quick settings Bluetooth and Galaxy Buds tiles: the one connected
// device's name or "기기 N개 연결됨"; empty when nothing (of that kind) is connected. Blocks briefly.
struct ConnectedNames {
    std::wstring all, buds;
};
ConnectedNames ConnectedCaptions();
// The battery Windows has for the Bluetooth device of this name (0..100), or -1.
int DeviceBattery(const std::wstring& name);
// The PC's battery (0..100), or -1 when it has none.
int PcBattery();

}  // namespace otb
