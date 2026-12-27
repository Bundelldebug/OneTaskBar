#include "shell/Pins.h"

#include <mutex>
#include <windows.h>
#include <shlobj.h>
#include <propkey.h>
#include <propsys.h>

#include <algorithm>
#include <climits>
#include <cwctype>
#include <map>

#include "core/Com.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/WebAppId.h"

namespace otb {

namespace {
constexpr const wchar_t kFolderKey[] = L"place:d:", kFileKey[] = L"place:f:", kGroupKey[] = L"place:g:", kDividerKey[] = L"place:s:";
}

Place PlaceOf(const Pin& pin) {
    if (pin.key.starts_with(kFolderKey)) return Place::Folder;
    if (pin.key.starts_with(kGroupKey)) return Place::Group;
    if (pin.key.starts_with(kDividerKey)) return Place::Divider;
    return pin.key.starts_with(kFileKey) ? Place::File : Place::None;
}

Pin PlacePin(const std::wstring& path, Place kind) {
    Pin pin;
    pin.target = path;
    while (pin.target.size() > 3 && pin.target.back() == L'\\') pin.target.pop_back();
    pin.name = pin.target.substr(pin.target.find_last_of(L"\\/") + 1);
    if (pin.name.empty()) pin.name = pin.target;
    if (kind != Place::None) {
        pin.key = (kind == Place::Folder ? kFolderKey : kind == Place::Group ? kGroupKey : kind == Place::Divider ? kDividerKey : kFileKey) + pin.target;
        return pin;
    }
    pin.key = pin.target;
    if (webapp::EndsWithLower(pin.target, L".exe")) pin.executable = pin.target;
    if (const size_t dot = pin.name.find_last_of(L'.'); dot != std::wstring::npos && dot > 0) pin.name.resize(dot);
    return pin;
}

namespace {
std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

std::vector<Pin> ReadPins(const Json& list) {
    std::vector<Pin> pins;
    for (const auto& item : list.Items()) {
        Pin pin;
        pin.key = item["Key"].String();
        pin.name = item["Name"].String();
        pin.appId = item["AppID"].String();
        pin.target = item["Target"].String();
        pin.executable = item["Executable"].String();
        pin.hidden = item["Hidden"].Bool();
        if (pin.hidden || pin.key.empty()) continue;
        if (pin.appId.empty() && webapp::EndsWithLower(pin.target, L".lnk")) {
            std::wstring synthesized = webapp::SynthesizeAppId(pin.executable, webapp::ReadShortcutArgs(pin.target));
            if (!synthesized.empty()) pin.appId = std::move(synthesized);
        }
        pins.push_back(std::move(pin));
    }
    return pins;
}

static void ReadTaskbarLink(auto& pins, std::wstring& folder, auto& found) {
    std::wstring file = found.cFileName;
    // A shortcut is opened once and again when it was written; the dock and its widget ask every half minute.
    struct Known {
        FILETIME written;
        DWORD size;
        Pin pin;
    };
    static std::mutex gate;
    static std::map<std::wstring, Known> links;
    {
        std::lock_guard<std::mutex> lock(gate);
        auto known = links.find(folder + file);
        if (known != links.end() && CompareFileTime(&known->second.written, &found.ftLastWriteTime) == 0 && known->second.size == found.nFileSizeLow) {
            pins.push_back(known->second.pin);
            return;
        }
    }
    bool read = false;
    Pin pin;
    pin.target = folder + file;
    pin.name = file.substr(0, file.size() - 4);
    Com<IShellLinkW> link;
    Com<IPersistFile> stored;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, link.PutVoid())) &&
        SUCCEEDED(link->QueryInterface(IID_IPersistFile, stored.PutVoid())) && SUCCEEDED(stored->Load(pin.target.c_str(), STGM_READ))) {
        read = true;
        wchar_t path[MAX_PATH * 2] = L"";
        if (SUCCEEDED(link->GetPath(path, ARRAYSIZE(path), nullptr, 0))) pin.executable = path;
        Com<IPropertyStore> properties;
        if (SUCCEEDED(link->QueryInterface(IID_IPropertyStore, properties.PutVoid()))) {
            PROPVARIANT value{};
            if (SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal) pin.appId = value.pwszVal;
            PropVariantClear(&value);
        }
        if (webapp::ExtractCrxToken(pin.appId).empty()) {
            wchar_t args[2048] = L"";
            if (SUCCEEDED(link->GetArguments(args, ARRAYSIZE(args))) && args[0]) {
                std::wstring synthesized = webapp::SynthesizeAppId(pin.executable, args);
                if (!synthesized.empty()) pin.appId = std::move(synthesized);
            }
        }
    }
    // File Explorer's shortcut names no program.
    if (pin.executable.empty() && (pin.name == L"File Explorer" || pin.name == L"파일 탐색기")) {
        wchar_t windows[MAX_PATH] = L"";
        GetWindowsDirectoryW(windows, MAX_PATH);
        pin.executable = std::wstring(windows) + L"\\explorer.exe";
        pin.target = pin.executable;
        pin.appId = L"Microsoft.Windows.Explorer";
    }
    pin.key = pin.appId.empty() ? pin.target : pin.appId;
    if (read) {
        std::lock_guard<std::mutex> lock(gate);
        links[folder + file] = Known{found.ftLastWriteTime, found.nFileSizeLow, pin};
    }
    pins.push_back(std::move(pin));
}

// C# Catalog.ReadPins without the C# app's resolved list (a PC that never ran it): the apps pinned to the Windows
// taskbar, from their shortcuts, with dock-pins.json applied (unpinned ones left out, added ones at the end).
std::vector<Pin> TaskbarPins() {
    std::vector<Pin> pins;
    PWSTR roaming = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)))
        folder = std::wstring(roaming) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar\\";
    CoTaskMemFree(roaming);
    WIN32_FIND_DATAW found{};
    HANDLE search = folder.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((folder + L"*.lnk").c_str(), &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            ReadTaskbarLink(pins, folder, found);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    Json saved = Json::ReadFile(LegacyDataFolder() + L"\\dock-pins.json");
    for (const auto& row : saved.Items()) {
        std::wstring key = row["Key"].String();
        if (key.empty()) continue;
        auto same = std::find_if(pins.begin(), pins.end(), [&](const Pin& pin) { return Lower(pin.key) == Lower(key); });
        if (row["Hidden"].Bool()) {
            if (same != pins.end()) pins.erase(same);
        } else if (same == pins.end()) {
            Pin pin;
            pin.key = key;
            pin.name = row["Name"].String();
            pin.appId = row["AppID"].String();
            pin.target = row["Target"].String();
            pin.executable = row["Executable"].String();
            pins.push_back(std::move(pin));
        }
    }
    return pins;
}

std::map<std::wstring, int> ranks;
bool loaded = false;

const std::map<std::wstring, int>& Ranks() {
    if (!loaded) {
        loaded = true;
        auto layout = Json::ReadFile(LegacyDataFolder() + L"\\layout.json");
        int rank = 0;
        for (const auto& key : layout["dock.apps"].Items()) ranks.emplace(Lower(key.String()), rank++);
    }
    return ranks;
}
}  // namespace

void ReloadDockOrder() {
    ranks.clear();
    loaded = false;
}

std::wstring LegacyDataFolder() {
    // Tests point the native app at a copy of the data (the owner's files are never the test bed).
    wchar_t copy[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", copy, MAX_PATH) > 0) return copy;
    PWSTR local = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) folder = local;
    CoTaskMemFree(local);
    return folder + L"\\OneTaskBar\\Data";
}

int DockRank(const std::wstring& key) {
    const auto& ranks = Ranks();
    auto found = ranks.find(Lower(key));
    return found == ranks.end() ? INT_MAX : found->second;
}

std::vector<Pin> LoadDockPins() {
    auto cache = Json::ReadFile(LegacyDataFolder() + L"\\startup-dock-cache.json");
    auto pins = ReadPins(cache["Pins"]);
    const char* source = "startup-dock-cache.json";
    if (pins.empty() && cache.IsNull()) {
        pins = TaskbarPins();
        source = "the Windows taskbar";
    } else if (pins.empty()) {
        pins = ReadPins(Json::ReadFile(LegacyDataFolder() + L"\\dock-pins.json"));
        source = "dock-pins.json";
    }
    std::stable_sort(pins.begin(), pins.end(), [](const Pin& a, const Pin& b) { return DockRank(a.key) < DockRank(b.key); });
    // Asked for every half minute: said once, and again when it changes.
    static std::mutex gate;
    static std::string said;
    std::string line = "visible dock pins: " + std::to_string(pins.size()) + " from " + source;
    std::lock_guard<std::mutex> lock(gate);
    if (line != said) Log("pins", said = std::move(line));
    return pins;
}

}  // namespace otb
