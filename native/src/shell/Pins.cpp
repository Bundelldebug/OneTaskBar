#include "shell/Pins.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <climits>
#include <cwctype>
#include <map>

#include "core/Json.h"
#include "core/Log.h"

namespace otb {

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
        pins.push_back(std::move(pin));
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
    if (pins.empty()) {
        pins = ReadPins(Json::ReadFile(LegacyDataFolder() + L"\\dock-pins.json"));
        source = "dock-pins.json";
    }
    std::stable_sort(pins.begin(), pins.end(), [](const Pin& a, const Pin& b) { return DockRank(a.key) < DockRank(b.key); });
    Log("pins", "visible dock pins: " + std::to_string(pins.size()) + " from " + source);
    return pins;
}

}  // namespace otb
