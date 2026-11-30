#include "system/DeviceLevels.h"

#include <windows.h>
#include <bluetoothapis.h>
#include <cfgmgr32.h>
#include <devpropdef.h>

#include <algorithm>
#include <cwctype>
#include <map>

namespace otb {

namespace {

const DEVPROPKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
const DEVPROPKEY kDescription = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 2};
const DEVPROPKEY kBattery = {{0x104ea319, 0x6ee2, 0x4701, {0xbd, 0x47, 0x8d, 0xdb, 0xf4, 0x25, 0xbb, 0xe5}}, 2};

// BudsConnectionTracker.Normalize: no "LE " prefix, no spaces, upper case.
std::wstring Normalize(std::wstring name) {
    if (name.size() > 3 && (name[0] == L'L' || name[0] == L'l') && (name[1] == L'E' || name[1] == L'e') && (name[2] == L'_' || name[2] == L' ' || name[2] == L'-'))
        name = name.substr(3);
    std::wstring result;
    for (wchar_t c : name)
        if (!iswspace(c)) result += wchar_t(towupper(c));
    return result;
}

// BudsInfo.IsBuds.
bool IsBuds(const std::wstring& name) {
    std::wstring upper = Normalize(name);
    return upper.find(L"BUDS") != std::wstring::npos;
}

std::wstring Text(DEVINST instance, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    ULONG size = 0;
    if (CM_Get_DevNode_PropertyW(instance, &key, &type, nullptr, &size, 0) != CR_BUFFER_SMALL || size < 2) return L"";
    std::wstring text(size / 2, L'\0');
    if (CM_Get_DevNode_PropertyW(instance, &key, &type, reinterpret_cast<PBYTE>(text.data()), &size, 0) != CR_SUCCESS) return L"";
    while (!text.empty() && text.back() == L'\0') text.pop_back();
    return text;
}

// Battery levels by normalized device name, from the present Bluetooth device nodes.
std::map<std::wstring, int> WindowsLevels() {
    std::map<std::wstring, int> levels;
    for (const wchar_t* filter : {L"BTHLE", L"BTHENUM"}) {
        ULONG size = 0;
        if (CM_Get_Device_ID_List_SizeW(&size, filter, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS || size < 2 || size > 262144) continue;
        std::wstring buffer(size, L'\0');
        if (CM_Get_Device_ID_ListW(filter, buffer.data(), size, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS) continue;
        int seen = 0;
        for (const wchar_t* id = buffer.c_str(); *id && seen < 256; id += wcslen(id) + 1, ++seen) {
            DEVINST instance = 0;
            if (CM_Locate_DevNodeW(&instance, const_cast<DEVINSTID_W>(id), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
            DEVPROPTYPE type = 0;
            BYTE value[8] = {};
            ULONG length = sizeof(value);
            if (CM_Get_DevNode_PropertyW(instance, &kBattery, &type, value, &length, 0) != CR_SUCCESS || length == 0) continue;
            int percent = length >= 4 ? *reinterpret_cast<int*>(value) : value[0];
            if (percent < 0 || percent > 100) continue;
            std::wstring name = Text(instance, kFriendlyName);
            if (name.empty()) name = Text(instance, kDescription);
            if (!name.empty()) levels[Normalize(name)] = percent;
        }
    }
    return levels;
}

const char* Icon(ULONG classOfDevice, const std::wstring& name) {
    if (IsBuds(name)) return "headphones";
    switch ((classOfDevice >> 8) & 0x1F) {
    case 1: return "computer";
    case 2: return "phone";
    case 4: return "headphones";
    case 5: return (classOfDevice & 0x80) ? "mouse" : (classOfDevice & 0x40) ? "keyboard" : "devices";
    default: return "bluetooth";
    }
}

}  // namespace

std::vector<DeviceLevel> ConnectedLevels() {
    std::vector<DeviceLevel> result;
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &device);
    if (!find) return result;
    std::map<std::wstring, int> levels;
    bool read = false;
    do {
        if (!device.fConnected) continue;
        if (!read) {
            levels = WindowsLevels();
            read = true;
        }
        std::wstring name = device.szName;
        auto level = levels.find(Normalize(name));
        if (level == levels.end()) continue;
        bool twice = std::any_of(result.begin(), result.end(), [&](const DeviceLevel& seen) { return Normalize(seen.name) == Normalize(name); });
        if (twice) continue;
        DeviceLevel entry;
        entry.name = name;
        entry.buds = IsBuds(name);
        entry.icon = Icon(device.ulClassofDevice, name);
        entry.level = level->second;
        result.push_back(entry);
        device.dwSize = sizeof(device);
    } while (BluetoothFindNextDevice(find, &device));
    BluetoothFindDeviceClose(find);
    return result;
}

ConnectedNames ConnectedCaptions() {
    ConnectedNames result;
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &device);
    if (!find) return result;
    // One entry per device: a dual-mode device lists a classic and an "LE " name, and the classic one is shown.
    std::map<std::wstring, std::wstring> connected;
    do {
        if (device.fConnected && device.szName[0]) {
            std::wstring name = device.szName, &kept = connected[Normalize(name)];
            if (kept.empty() || name.size() < kept.size()) kept = name;
        }
        device.dwSize = sizeof(device);
    } while (BluetoothFindNextDevice(find, &device));
    BluetoothFindDeviceClose(find);
    auto caption = [](const std::vector<std::wstring>& names) {
        return names.empty() ? std::wstring() : names.size() == 1 ? names[0] : L"기기 " + std::to_wstring(names.size()) + L"개 연결됨";
    };
    std::vector<std::wstring> all, buds;
    for (const auto& [key, name] : connected) {
        all.push_back(name);
        if (IsBuds(name)) buds.push_back(name);
    }
    result.all = caption(all);
    result.buds = caption(buds);
    return result;
}

int DeviceBattery(const std::wstring& name) {
    auto levels = WindowsLevels();
    auto found = levels.find(Normalize(name));
    return found == levels.end() ? -1 : found->second;
}

int PcBattery() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || (status.BatteryFlag & 128) || status.BatteryLifePercent > 100) return -1;
    return status.BatteryLifePercent;
}

}  // namespace otb
