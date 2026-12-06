#include "custom/PrismOverride.h"

#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#include "core/Log.h"
#include "ui/Loc.h"

namespace otb::custom {
namespace {

// Prism rewrites the file at least every 5 s while it runs; older than this means Prism is gone.
constexpr long long kStaleMs = 15000;
constexpr int kSchema = 1;

long long NowMs() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    const unsigned long long ticks = (unsigned long long)time.dwHighDateTime << 32 | time.dwLowDateTime;
    return (long long)(ticks / 10000ull) - 11644473600000ll;
}

std::wstring LocalAppData() {
    wchar_t base[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH) ? std::wstring(base) : std::wstring{};
}

// %LOCALAPPDATA%\Prism\override-state.json (ONETASKBAR_PRISM_STATE replaces it for checks).
std::wstring StateFile() {
    wchar_t custom[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"ONETASKBAR_PRISM_STATE", custom, MAX_PATH)) return custom;
    const auto base = LocalAppData();
    return base.empty() ? std::wstring{} : base + L"\\Prism\\override-state.json";
}

// Prism's own record of its program, else its usual install place.
std::wstring PrismProgram(const Json& state) {
    std::wstring program = state["program"].String();
    if (!program.empty() && PathFileExistsW(program.c_str())) return program;
    const auto base = LocalAppData();
    program = base.empty() ? std::wstring{} : base + L"\\Programs\\Prism\\Prism.exe";
    return !program.empty() && PathFileExistsW(program.c_str()) ? program : std::wstring{};
}

struct Peer {
    std::wstring id, name, title, artist;
};

// The devices that play now, from the file's text. False for a file that is not Prism's state, of another schema or stale.
bool ReadState(const Json& state, long long now, std::vector<Peer>& playing) {
    playing.clear();
    if (state.Type() != Json::Kind::Object || int(state["schema"].Number(0)) != kSchema) return false;
    const long long updated = (long long)state["updatedMs"].Number(0);
    if (updated <= 0 || now - updated > kStaleMs || updated - now > kStaleMs) return false;
    const std::wstring self = state["self"]["id"].String();
    for (const auto& peer : state["peers"].Items()) {
        if (!peer["online"].Bool(true) || !peer["playing"].Bool(false)) continue;
        Peer found{peer["id"].String(), peer["name"].String(), peer["title"].String(), peer["artist"].String()};
        if (found.id.empty() || found.id == self) continue;
        playing.push_back(std::move(found));
    }
    return true;
}

struct Cache {
    std::wstring path;
    FILETIME written{};
    Json state;
};

Cache& TheCache() {
    static Cache cache;
    return cache;
}

}  // namespace

std::vector<activity::Item> PrismOverrideItems(const Json& settings) {
    if (!settings["LivePrismOverride"].Bool(true)) return {};
    const std::wstring path = StateFile();
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return {};
    // read again only when Prism wrote it (the worker asks every second).
    auto& cache = TheCache();
    if (cache.path != path || CompareFileTime(&cache.written, &info.ftLastWriteTime) != 0) {
        cache.path = path;
        cache.written = info.ftLastWriteTime;
        cache.state = Json::ReadFile(path);
    }
    std::vector<Peer> playing;
    if (!ReadState(cache.state, NowMs(), playing)) return {};
    const std::wstring program = PrismProgram(cache.state);
    std::vector<activity::Item> items;
    for (const auto& peer : playing) {
        activity::Item item;
        item.kind = activity::Kind::PrismOverride;
        item.running = false;
        item.title = peer.name.empty() ? L"Prism" : peer.name;
        item.detail = peer.title;
        if (!peer.artist.empty()) item.detail += (item.detail.empty() ? L"" : L" · ") + peer.artist;
        if (item.detail.empty()) item.detail = loc::Say(L"재생 중", L"Playing", L"再生中", L"正在播放");
        item.label = peer.id;
        item.key = L"prism|" + peer.id + L"|" + peer.title;
        item.icon = item.launchTarget = program;
        items.push_back(std::move(item));
        if (items.size() == 2) break;
    }
    return items;
}

bool OpenPrismOverride(const activity::Item& item) {
    if (item.kind != activity::Kind::PrismOverride) return false;
    if (item.launchTarget.empty()) return true;
    const std::wstring program = item.launchTarget;
    const std::wstring arguments = item.label.empty() ? L"--override-open" : L"--override-pull \"" + item.label + L"\"";
    // Prism takes the device's playback over to this PC (an older Prism just comes to the front).
    std::thread([program, arguments] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", program.c_str(), arguments.c_str(), nullptr, SW_SHOWNORMAL);
        CoUninitialize();
    }).detach();
    Log("prism", "asked Prism to take over a device's playback");
    return true;
}

void StopPrismOverride() { TheCache() = Cache{}; }

bool PrismOverrideSelfTest() {
    const long long now = NowMs();
    auto state = [&](long long updated, int schema, const char* peers) {
        return Json::Parse("{\"schema\":" + std::to_string(schema) + ",\"updatedMs\":" + std::to_string(updated) + ",\"self\":{\"id\":\"pc-1\",\"name\":\"This PC\"},\"peers\":" + peers + "}");
    };
    const char* two = "[{\"id\":\"phone-1\",\"name\":\"Galaxy\",\"online\":true,\"playing\":true,\"title\":\"Song\",\"artist\":\"Artist\"},"
                      "{\"id\":\"tab-1\",\"name\":\"Tab\",\"online\":true,\"playing\":false,\"title\":\"Other\"},"
                      "{\"id\":\"pc-1\",\"name\":\"This PC\",\"online\":true,\"playing\":true,\"title\":\"Mine\"},"
                      "{\"id\":\"watch-1\",\"name\":\"Watch\",\"online\":false,\"playing\":true,\"title\":\"Gone\"}]";
    std::vector<Peer> playing;
    const bool fresh = ReadState(state(now - 2000, 1, two), now, playing) && playing.size() == 1 && playing[0].id == L"phone-1" && playing[0].title == L"Song";
    const bool stale = !ReadState(state(now - 60000, 1, two), now, playing) && playing.empty();
    const bool schema = !ReadState(state(now, 2, two), now, playing);
    const bool malformed = !ReadState(Json::Parse("{not json"), now, playing);
    const bool paused = ReadState(state(now, 1, "[{\"id\":\"phone-1\",\"playing\":false}]"), now, playing) && playing.empty();
    Log("prism", "state reader: fresh " + std::to_string(fresh) + ", stale " + std::to_string(stale) + ", schema " + std::to_string(schema) + ", malformed " +
                     std::to_string(malformed) + ", paused " + std::to_string(paused));
    return fresh && stale && schema && malformed && paused;
}

}  // namespace otb::custom
