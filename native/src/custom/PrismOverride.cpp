#include "custom/PrismOverride.h"

#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <winhttp.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/Background.h"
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
    std::wstring id, name, title, artist, art, artFile;
};

// Remote covers come only from the music services' image servers, over https (as Prism's SanitizeRemoteArtUrl).
bool ArtHostAllowed(const std::wstring& host) {
    std::wstring lower = host;
    for (auto& c : lower) c = wchar_t(towlower(c));
    for (const wchar_t* suffix : {L".scdn.co", L".spotifycdn.com", L".ytimg.com", L".ggpht.com", L".googleusercontent.com", L".mzstatic.com"}) {
        const std::wstring end = suffix;
        if (lower.size() > end.size() && lower.compare(lower.size() - end.size(), end.size(), end) == 0) return true;
    }
    return false;
}

std::vector<unsigned char> Fetch(const std::wstring& url) {
    std::vector<unsigned char> data;
    if (url.size() > 512) return data;
    URL_COMPONENTS parts{sizeof(parts)};
    wchar_t host[256]{}, path[1024]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = ARRAYSIZE(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(url.c_str(), DWORD(url.size()), 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS || !ArtHostAllowed(host)) return data;
    HINTERNET session = WinHttpOpen(L"OneTaskBar", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!session) return data;
    WinHttpSetTimeouts(session, 2500, 2500, 2500, 2500);
    HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    DWORD status = 0, size = sizeof(status);
    if (request && WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr) && status == 200) {
        unsigned char buffer[16384];
        DWORD read = 0;
        while (data.size() <= 4194304 && WinHttpReadData(request, buffer, sizeof(buffer), &read) && read) data.insert(data.end(), buffer, buffer + read);
        if (data.size() > 4194304) data.clear();
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return data;
}

// The cover as a local picture: Prism's own copy (artFile) first, else the https cover saved once into the data folder
// (the newest 8 kept). Runs on the live-sources worker; a cover that failed is tried again a minute later.
std::wstring CoverFile(const Peer& peer) {
    if (!peer.artFile.empty() && PathFileExistsW(peer.artFile.c_str())) return peer.artFile;
    if (peer.art.empty()) return {};
    static std::map<std::wstring, std::wstring> saved;
    static std::map<std::wstring, ULONGLONG> failed;  // a cover that did not load is asked for again after a minute
    if (auto found = saved.find(peer.art); found != saved.end() && PathFileExistsW(found->second.c_str())) return found->second;
    if (auto miss = failed.find(peer.art); miss != failed.end() && GetTickCount64() - miss->second < 60000) return {};
    const auto folder = std::filesystem::path(DataFolder()) / L"prism-covers";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    const auto file = folder / (std::to_wstring(std::hash<std::wstring>{}(peer.art)) + L".cover");
    if (!std::filesystem::exists(file, error)) {
        const auto bytes = Fetch(peer.art);
        if (bytes.empty()) {
            failed[peer.art] = GetTickCount64();
            return {};
        }
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        // keep the newest few
        std::vector<std::filesystem::directory_entry> all;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error)) all.push_back(entry);
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.last_write_time() > b.last_write_time(); });
        for (size_t i = 8; i < all.size(); ++i) std::filesystem::remove(all[i].path(), error);
    }
    saved[peer.art] = file.wstring();
    return file.wstring();
}

// The devices that play now, from the file's text. False for a file that is not Prism's state, of another schema or stale.
bool ReadState(const Json& state, long long now, std::vector<Peer>& playing) {
    playing.clear();
    if (state.Type() != Json::Kind::Object || int(state["schema"].Number(0)) != kSchema) return false;
    const long long updated = (long long)state["updatedMs"].Number(0);
    if (updated <= 0 || now - updated > kStaleMs || updated - now > kStaleMs) return false;
    const std::wstring self = state["self"]["id"].String();
    for (const auto& peer : state["peers"].Items()) {
        if (!peer["online"].Bool(true) || !peer["playing"].Bool(false)) continue;
        Peer found{peer["id"].String(), peer["name"].String(), peer["title"].String(), peer["artist"].String(), peer["art"].String(), peer["artFile"].String()};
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
        item.launchTarget = program;
        // the record shows the album cover; Prism's icon only while there is none.
        const std::wstring cover = CoverFile(peer);
        item.icon = cover.empty() ? program : cover;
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
    background::Run("PrismOverride.OpenPrismOverride", [program, arguments] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", program.c_str(), arguments.c_str(), nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(com)) CoUninitialize();
    });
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
