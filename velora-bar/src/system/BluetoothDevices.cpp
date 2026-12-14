#include "system/BluetoothDevices.h"

#include <bluetoothapis.h>

#include <algorithm>
#include <map>
#include <string>

#include "core/Log.h"
#include "custom/Widgets.h"
#include "system/DeviceLevels.h"

namespace otb {

namespace {

// BluetoothPeer.From: the icon from the class of device (major 1 computer, 2 phone, 4 audio, 5 peripheral).
const char* IconFor(ULONG cod) {
    int major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x3F;
    if (major == 1) return "computer";
    if (major == 2) return "phone";
    if (major == 4) return minor == 1 || minor == 2 || minor == 6 ? "headphones" : minor == 4 ? "microphone" : "volume";
    if (major == 5) return (minor & 32) ? "mouse" : (minor & 16) ? "keyboard" : "bluetooth";
    return "bluetooth";
}

void Collect(std::map<ULONGLONG, BluetoothPeer>& found, bool inquiry, UCHAR multiplier) {
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    search.fReturnConnected = TRUE;
    search.fReturnUnknown = inquiry;
    search.fIssueInquiry = inquiry;
    search.cTimeoutMultiplier = multiplier;
    BLUETOOTH_DEVICE_INFO info{sizeof(info)};
    HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &info);
    if (!find) return;
    do {
        if (!info.szName[0]) continue;
        BluetoothPeer peer;
        peer.name = info.szName;
        peer.address = info.Address.ullLong;
        peer.paired = info.fAuthenticated || info.fRemembered;
        peer.connected = info.fConnected;
        // the same rules as the battery widget (names first: buds, earphones, watches...).
        peer.icon = custom::RefineDeviceIcon(IconFor(info.ulClassofDevice), peer.name);
        auto existing = found.find(peer.address);
        if (existing == found.end() || !existing->second.paired) found[peer.address] = peer;
        info = BLUETOOTH_DEVICE_INFO{sizeof(info)};
    } while (BluetoothFindNextDevice(find, &info));
    BluetoothFindDeviceClose(find);
}

// The A2DP sink, hands-free, headset and HID services BluetoothLink switches.
const GUID kServices[] = {
    {0x0000110B, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}},
    {0x0000111E, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}},
    {0x00001108, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}},
    {0x00001124, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}},
};

}  // namespace

static BluetoothSnapshot AddBluetoothDevice(auto& snapshot, auto& found) {
    // a dual-mode device answers twice (its classic and its "LE" address); one entry, the connected or
    // registered one, with the name without the LE mark.
    auto plain = [](std::wstring name) {
        if (name.size() > 3 && (name.compare(0, 3, L"LE-") == 0 || name.compare(0, 3, L"LE ") == 0)) name = name.substr(3);
        std::wstring key;
        for (wchar_t c : name)
            if (!iswspace(c)) key += wchar_t(towupper(c));
        return key;
    };
    std::map<std::wstring, BluetoothPeer> byName;
    for (auto& entry : found) {
        BluetoothPeer peer = entry.second;
        auto& kept = byName[plain(peer.name)];
        bool better = kept.name.empty() || (peer.connected && !kept.connected) || (peer.connected == kept.connected && peer.paired && !kept.paired) ||
                      (peer.connected == kept.connected && peer.paired == kept.paired && peer.name.size() < kept.name.size());
        if (better) {
            if (!kept.name.empty() && std::string(peer.icon) == "bluetooth") peer.icon = kept.icon;
            kept = peer;
        }
    }
    std::string list;
    for (auto& entry : byName) {
        snapshot.devices.push_back(entry.second);
        if (entry.second.paired || entry.second.connected) {
            std::string name = Narrow(entry.second.name);
            list += (list.empty() ? "" : ", ") + name + " [" + entry.second.icon + (entry.second.connected ? ", connected]" : "]");
        }
    }
    Log("bluetooth", "registered: " + list);
    std::stable_sort(snapshot.devices.begin(), snapshot.devices.end(), [](const BluetoothPeer& a, const BluetoothPeer& b) {
        if (a.paired != b.paired) return a.paired;
        if (a.connected != b.connected) return a.connected;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return snapshot;
}

BluetoothSnapshot ScanBluetooth(const std::atomic<bool>& cancel) {
    BluetoothSnapshot snapshot;
    std::map<ULONGLONG, BluetoothPeer> found;
    BLUETOOTH_FIND_RADIO_PARAMS radioSearch{sizeof(radioSearch)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND radios = BluetoothFindFirstRadio(&radioSearch, &radio);
    if (!radios) {
        snapshot.notice = L"블루투스 검색을 시작하지 못했습니다. 장치 상태를 확인해 주세요.";
        return snapshot;
    }
    CloseHandle(radio);
    BluetoothFindRadioClose(radios);
    Collect(found, false, 0);
    // A 3 x 1.28 s inquiry, about as long as the C# watcher's 4.5 s.
    if (!cancel) Collect(found, true, 3);
    // the Low Energy devices Windows has (mice, keyboards, pens) — the classic search never lists them.
    for (const auto& device : LowEnergyDevices()) {
        BluetoothPeer peer;
        peer.name = device.name;
        peer.address = device.address ? device.address : (0xFE0000000000ULL | found.size());
        peer.paired = true;
        peer.connected = device.connected;
        peer.icon = device.icon;
        auto existing = found.find(peer.address);
        if (existing == found.end()) found[peer.address] = peer;
        else if (peer.connected) existing->second.connected = true;
    }
    return AddBluetoothDevice(snapshot, found);
}

std::wstring SetBluetoothLink(ULONGLONG address, bool connect) {
    BLUETOOTH_FIND_RADIO_PARAMS search{sizeof(search)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&search, &radio);
    bool any = false;
    if (find) {
        do {
            BLUETOOTH_DEVICE_INFO info{sizeof(info)};
            info.Address.ullLong = address;
            if (BluetoothGetDeviceInfo(radio, &info) == ERROR_SUCCESS) {
                // Switching a service off ends the link; switching it on again lets the device connect when it next can.
                for (const GUID& service : kServices) {
                    GUID id = service;
                    if (connect) {
                        BluetoothSetServiceState(radio, &info, &id, BLUETOOTH_SERVICE_DISABLE);
                        Sleep(120);
                        any |= BluetoothSetServiceState(radio, &info, &id, BLUETOOTH_SERVICE_ENABLE) == ERROR_SUCCESS;
                    } else {
                        any |= BluetoothSetServiceState(radio, &info, &id, BLUETOOTH_SERVICE_DISABLE) == ERROR_SUCCESS;
                    }
                }
                if (!connect) {
                    Sleep(700);
                    for (const GUID& service : kServices) {
                        GUID id = service;
                        BluetoothSetServiceState(radio, &info, &id, BLUETOOTH_SERVICE_ENABLE);
                    }
                }
            }
            CloseHandle(radio);
        } while (BluetoothFindNextRadio(find, &radio));
        BluetoothFindRadioClose(find);
    }
    if (any) return connect ? L"연결했습니다" : L"연결을 끊었습니다";
    return connect ? L"연결하지 못했습니다. 기기가 켜져 있고 가까이 있는지 확인해 주세요." : L"연결을 끊지 못했습니다.";
}

std::wstring PairBluetooth(ULONGLONG address, bool paired, HWND owner) {
    if (paired) {
        BLUETOOTH_ADDRESS target;
        target.ullLong = address;
        return BluetoothRemoveDevice(&target) == ERROR_SUCCESS ? L"Unpaired" : L"Failed";
    }
    BLUETOOTH_DEVICE_INFO info{sizeof(info)};
    info.Address.ullLong = address;
    DWORD result = BluetoothAuthenticateDeviceEx(owner, nullptr, &info, nullptr, MITMProtectionNotRequired);
    return result == ERROR_SUCCESS ? L"Paired" : result == ERROR_CANCELLED ? L"Canceled" : L"Failed";
}

}  // namespace otb
