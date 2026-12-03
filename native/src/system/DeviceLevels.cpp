#include "system/DeviceLevels.h"
#include "core/Log.h"

#include <windows.h>
#include <bluetoothapis.h>
#include <cfgmgr32.h>
#include <devpropdef.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <mutex>
#include <regex>
#include <thread>

namespace otb {

namespace {
// What a device is by its name (its class of device is often just "audio" or missing): earbuds named "Buds4 Pro",
// a watch, a mouse... The name wins over a headphones class for earbuds.
bool NameHas(const std::wstring& name, const wchar_t* pattern) {
    return std::regex_search(name, std::wregex(pattern, std::regex::icase));
}
const char* FromName(const std::wstring& name, const char* fallback) {
    if (name.find_first_not_of(L" \t") == std::wstring::npos) return fallback;
    if (NameHas(name, L"buds|airpods|earbud|earphone|\\bear ?\\(|\\bear\\b|in-?ear|이어폰|이어버드|버즈|\\btws\\b|wf-|\\bpods\\b")) return "earbuds";
    if (NameHas(name, L"watch|\\bband\\b|\\bfit\\d|gear s|garmin|amazfit|mi band")) return "watch";
    if (NameHas(name, L"\\btab\\b|galaxy tab|ipad")) return "tablet";
    if (NameHas(name, L"galaxy (s|z|a|note|m)\\s?\\d|\\bz ?(flip|fold)|iphone|pixel \\d|phone|\\bsm-[a-z]\\d")) return "phone";
    if (NameHas(name, L"headset|headphone|wh-|\\bqc\\s?\\d|\\bbose\\b|\\bjbl\\b|\\bsennheiser\\b|\\bmomentum\\b|\\bbeats\\b|\\bsteelseries\\b|\\barctis\\b|\\bhyperx\\b"))
        return "headphones";
    if (NameHas(name, L"keyboard|\\bkeys\\b|키보드")) return "keyboard";
    if (NameHas(name, L"mouse|\\bmx (master|anywhere)|마우스")) return "mouse";
    if (NameHas(name, L"controller|dualsense|dualshock|xbox|gamepad|joy-?con|pro controller")) return "gamepad";
    return fallback;
}
const char* RefineDeviceIcon(const char* icon, const std::wstring& name) {
    std::string kind = icon ? icon : "";
    if (kind.empty() || kind == "bluetooth" || kind == "volume" || kind == "devices") return FromName(name, kind.empty() ? "bluetooth" : icon);
    if ((kind == "headphones" || kind == "microphone") && FromName(name, "") == std::string("earbuds")) return "earbuds";
    return icon;
}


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

// the Bluetooth address in a device instance id (BTHLE\DEV_XXXXXXXXXXXX\..., BTHENUM\...&XXXXXXXXXXXX_C...),
// the last run of exactly 12 hex digits; 0 when there is none.
ULONGLONG AddressIn(const wchar_t* id) {
    ULONGLONG found = 0;
    for (const wchar_t* at = id; *at;) {
        const wchar_t* start = at;
        while (iswxdigit(*at)) ++at;
        if (at - start == 12) found = wcstoull(std::wstring(start, 12).c_str(), nullptr, 16);
        if (*at) ++at;
    }
    return found;
}

// Battery levels by normalized device name, from the present Bluetooth device nodes (and, custom, by address in
// byAddress: names differ between the radio list and the device nodes often enough to lose a device).
// Each caller gets its own copies: the Now Bar worker and the background refresh read at the same time.
std::map<std::wstring, int> WindowsLevels(std::map<ULONGLONG, int>& byAddress) {
    std::map<std::wstring, int> levels;
    byAddress.clear();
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
            if (ULONGLONG address = AddressIn(id)) byAddress[address] = percent;
        }
    }
    return levels;
}

// whether a Bluetooth device node is connected now ({83DA6326-97A6-4088-9453-A1923F573B29} 15, what the
// Settings app shows); unknown (-1) when Windows does not say, then a started child node (its HID part) counts.
int Connected(DEVINST instance) {
    static const DEVPROPKEY kConnected = {{0x83DA6326, 0x97A6, 0x4088, {0x94, 0x53, 0xA1, 0x92, 0x3F, 0x57, 0x3B, 0x29}}, 15};
    DEVPROPTYPE type = 0;
    BYTE value[4] = {};
    ULONG length = sizeof(value);
    if (CM_Get_DevNode_PropertyW(instance, &kConnected, &type, value, &length, 0) == CR_SUCCESS && type == DEVPROP_TYPE_BOOLEAN && length >= 1)
        return value[0] ? 1 : 0;
    DEVINST child = 0;
    if (CM_Get_Child(&child, instance, 0) != CR_SUCCESS) return -1;
    do {
        ULONG status = 0, problem = 0;
        if (CM_Get_DevNode_Status(&status, &problem, child, 0) == CR_SUCCESS && (status & DN_STARTED) && !problem) return 1;
    } while (CM_Get_Sibling(&child, child, 0) == CR_SUCCESS);
    return 0;
}

const char* Icon(ULONG classOfDevice, const std::wstring& name) {
    if (IsBuds(name)) return "earbuds";
    switch ((classOfDevice >> 8) & 0x1F) {
    case 1: return "computer";
    case 2: return "phone";
    case 4: return "headphones";
    case 5: return (classOfDevice & 0x80) ? "mouse" : (classOfDevice & 0x40) ? "keyboard" : "devices";
    default: return "bluetooth";
    }
}

}  // namespace

std::vector<LowEnergyDevice> LowEnergyDevices() {
    std::vector<LowEnergyDevice> devices;
    std::map<ULONGLONG, int> levels;
    WindowsLevels(levels);
    ULONG size = 0;
    if (CM_Get_Device_ID_List_SizeW(&size, L"BTHLE", CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS || size < 2 || size > 262144)
        return devices;
    std::wstring buffer(size, L'\0');
    if (CM_Get_Device_ID_ListW(L"BTHLE", buffer.data(), size, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS) return devices;
    int seen = 0;
    for (const wchar_t* id = buffer.c_str(); *id && seen < 256; id += wcslen(id) + 1, ++seen) {
        // The device itself (BTHLE\DEV_<address>\...), not its services.
        if (_wcsnicmp(id, L"BTHLE\\DEV_", 10) != 0) continue;
        DEVINST instance = 0;
        if (CM_Locate_DevNodeW(&instance, const_cast<DEVINSTID_W>(id), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        LowEnergyDevice device;
        device.name = Text(instance, kFriendlyName);
        if (device.name.empty()) device.name = Text(instance, kDescription);
        if (device.name.empty()) continue;
        device.address = AddressIn(id);
        device.connected = Connected(instance) == 1;
        auto level = levels.find(device.address);
        if (level != levels.end()) device.level = level->second;
        device.icon = RefineDeviceIcon("bluetooth", device.name);
        devices.push_back(device);
    }
    return devices;
}

namespace {
std::vector<DeviceLevel> ReadConnectedLevels();
}

// the Bluetooth search takes a few hundred milliseconds, and the battery widgets asked for it on the UI
// thread at every repaint. The last answer is given at once and read again in the background when older than 8 s.
std::vector<DeviceLevel> ConnectedLevels() {
    static std::mutex gate;
    static std::vector<DeviceLevel> cached;
    static ULONGLONG readAt = 0;
    static bool reading = false;
    std::unique_lock<std::mutex> lock(gate);
    if (!readAt) {
        lock.unlock();
        std::vector<DeviceLevel> first = ReadConnectedLevels();
        lock.lock();
        cached = first;
        readAt = GetTickCount64();
        return cached;
    }
    if (GetTickCount64() - readAt > 8000 && !reading) {
        reading = true;
        std::thread([] {
            std::vector<DeviceLevel> next = ReadConnectedLevels();
            std::lock_guard<std::mutex> done(gate);
            cached = std::move(next);
            readAt = GetTickCount64();
            reading = false;
        }).detach();
    }
    return cached;
}

namespace {
std::vector<DeviceLevel> ReadConnectedLevelsNow();
// one reading at a time (the first answer on the UI thread and the background refresh could run together,
// and the reading keeps shared state of its own — its last log line).
std::vector<DeviceLevel> ReadConnectedLevels() {
    static std::mutex reading;
    std::lock_guard<std::mutex> lock(reading);
    return ReadConnectedLevelsNow();
}
std::vector<DeviceLevel> ReadConnectedLevelsNow() {
    std::vector<DeviceLevel> result;
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &device);
    std::map<std::wstring, int> levels;
    std::map<ULONGLONG, int> byAddress;
    bool read = false;
    std::string unread;
    // with no classic device the Low Energy ones are still read (below).
    if (find) do {
        if (!device.fConnected) continue;
        if (!read) {
            levels = WindowsLevels(byAddress);
            read = true;
        }
        std::wstring name = device.szName;
        int percent = -1;
        auto byPlace = byAddress.find(device.Address.ullLong & 0xFFFFFFFFFFFFull);
        if (byPlace != byAddress.end()) {
            percent = byPlace->second;
        } else {
            auto level = levels.find(Normalize(name));
            if (level != levels.end()) percent = level->second;
            // Windows often keeps the level on a service's node ("... Hands-Free AG"): the same name first.
            if (percent < 0) {
                std::wstring key = Normalize(name);
                for (const auto& known : levels)
                    if (key.size() >= 4 && known.first.compare(0, key.size(), key) == 0) {
                        percent = known.second;
                        break;
                    }
            }
        }
        if (percent < 0) {
            // written down, so a device missing from the battery widget can be told apart.
            unread += (unread.empty() ? "" : ", ") + Narrow(name);
            device.dwSize = sizeof(device);
            continue;
        }
        bool twice = std::any_of(result.begin(), result.end(), [&](const DeviceLevel& seen) { return Normalize(seen.name) == Normalize(name); });
        if (twice) continue;
        DeviceLevel entry;
        entry.name = name;
        entry.buds = IsBuds(name);
        entry.icon = RefineDeviceIcon(Icon(device.ulClassofDevice, name), name);
        entry.level = percent;
        result.push_back(entry);
        device.dwSize = sizeof(device);
    } while (BluetoothFindNextDevice(find, &device));
    if (find) BluetoothFindDeviceClose(find);
    // the Low Energy ones (mice, keyboards, pens) the classic list above leaves out.
    for (const auto& device : LowEnergyDevices()) {
        if (!device.connected) continue;
        bool twice = std::any_of(result.begin(), result.end(), [&](const DeviceLevel& known) { return Normalize(known.name) == Normalize(device.name); });
        if (twice) continue;
        if (device.level < 0) {
            unread += (unread.empty() ? "" : ", ") + Narrow(device.name) + " (LE)";
            continue;
        }
        DeviceLevel entry;
        entry.name = device.name;
        entry.buds = IsBuds(device.name);
        entry.icon = device.icon;
        entry.level = device.level;
        result.push_back(entry);
    }
    std::string shown;
    for (const auto& entry : result) shown += (shown.empty() ? "" : ", ") + Narrow(entry.name) + " [" + entry.icon + " " + std::to_string(entry.level) + "%]";
    std::string line = "connected: " + shown + (unread.empty() ? "" : "; no battery reported: " + unread);
    static std::string lastLine;  // the background reader runs every 8 s: only changes are written
    if (line != lastLine) {
        lastLine = line;
        Log("bluetooth", line);
    }
    return result;
}
}  // namespace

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
    std::map<ULONGLONG, int> byAddress;
    auto levels = WindowsLevels(byAddress);
    auto found = levels.find(Normalize(name));
    return found == levels.end() ? -1 : found->second;
}

int PcBattery() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || (status.BatteryFlag & 128) || status.BatteryLifePercent > 100) return -1;
    return status.BatteryLifePercent;
}


std::vector<DeviceLevel> ConnectedDevices() {
    std::vector<DeviceLevel> all = ConnectedLevels();
    auto known = [&](const std::wstring& name) {
        return std::any_of(all.begin(), all.end(), [&](const DeviceLevel& d) { return Normalize(d.name) == Normalize(name); });
    };
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    if (HBLUETOOTH_DEVICE_FIND find = BluetoothFindFirstDevice(&search, &device)) {
        do {
            if (device.fConnected && device.szName[0] && !known(device.szName)) {
                DeviceLevel entry;
                entry.name = device.szName;
                entry.buds = IsBuds(entry.name);
                entry.icon = Icon(device.ulClassofDevice, entry.name);
                entry.level = -1;
                all.push_back(entry);
            }
            device.dwSize = sizeof(device);
        } while (BluetoothFindNextDevice(find, &device));
        BluetoothFindDeviceClose(find);
    }
    for (const auto& le : LowEnergyDevices())
        if (le.connected && !known(le.name)) {
            DeviceLevel entry;
            entry.name = le.name;
            entry.buds = IsBuds(le.name);
            entry.icon = le.icon;
            entry.level = le.level;
            all.push_back(entry);
        }
    return all;
}

}  // namespace otb
