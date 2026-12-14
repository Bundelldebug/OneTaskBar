#pragma once
#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace otb {

// The Bluetooth page's devices (C# WirelessScan.Bluetooth, BluetoothLink, BluetoothOperations) through the Win32
// Bluetooth API: the registered devices with their connection, then a short inquiry for new ones. Classic Bluetooth
// only: Bluetooth LE devices that are not paired over classic do not show (the C# AssociationEndpoint watcher sees
// them). All calls block; run them on a worker thread.
struct BluetoothPeer {
    std::wstring name;
    ULONGLONG address = 0;
    bool paired = false, connected = false;
    const char* icon = "bluetooth";  // BluetoothPeer.Icon from the class of device
    // BluetoothPeer.State.
    std::wstring State() const { return connected ? L"연결됨" : paired ? L"등록됨 · 연결 안 됨" : L"새 기기 · 페어링 가능"; }
};

struct BluetoothSnapshot {
    std::vector<BluetoothPeer> devices;  // registered first, then connected, then by name
    std::wstring notice;
};

BluetoothSnapshot ScanBluetooth(const std::atomic<bool>& cancel);
// BluetoothLink.Set: switches the audio and input services off (and, to connect, on again). Returns the status text.
std::wstring SetBluetoothLink(ULONGLONG address, bool connect);
// BluetoothOperations.Pair: pairs a new device (Windows asks for the code) or removes a registered one.
std::wstring PairBluetooth(ULONGLONG address, bool paired, HWND owner);

}  // namespace otb
