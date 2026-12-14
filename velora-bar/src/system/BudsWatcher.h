#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <set>
#include <string>

#include "system/DoNotDisturb.h"

namespace otb {

// Galaxy Buds connecting (C# BudsConnections): Windows' own Bluetooth connect events (GUID_BLUETOOTH_HCI_EVENT on the
// radio), so nothing is polled and nothing is connected or searched for. A paired device with a Buds name that was not
// connected before is reported 400 ms later, unless do-not-disturb or a full-screen app is on. Classic Bluetooth only
// (what the Buds play sound over). Lives on the UI thread.
class BudsWatcher {
public:
    BudsWatcher();
    ~BudsWatcher();
    BudsWatcher(const BudsWatcher&) = delete;
    BudsWatcher& operator=(const BudsWatcher&) = delete;
    // The device's name and the line under it ("연결됨 · 배터리 80%").
    std::function<void(const std::wstring& name, const std::wstring& detail)> connected;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    void Register();
    void Unregister();
    void Event(ULONGLONG address, bool up);
    void Report();

    HWND window = nullptr;
    HANDLE radio = nullptr;
    void* notification = nullptr;  // HDEVNOTIFY
    std::set<ULONGLONG> up;        // connected devices
    ULONGLONG pending = 0;
    std::unique_ptr<DoNotDisturb> quiet;
};

}  // namespace otb
