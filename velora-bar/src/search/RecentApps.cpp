#include "search/RecentApps.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>

#include <objbase.h>
#include <shlobj.h>

#include "shell/DataStore.h"
#include "search/SearchText.h"

namespace otb::recent {
namespace {
constexpr double kFileTimeEpoch = 504911232000000000.0;
constexpr double kMaxTicks = 3155378975999999999.0;
constexpr size_t kHistoryLimit = 64, kRecommendationLimit = 12;
std::mutex historyLock;

std::wstring Lower(std::wstring value) {
    if (!value.empty()) {
        CharLowerBuffW(value.data(), DWORD(value.size()));
    }
    return value;
}

std::wstring Key(const AppWindow& app) {
    return app.appId.empty() ? app.executable : app.appId;
}

bool Valid(const std::wstring& key, double ticks) {
    return !key.empty() && key.size() <= 32768 && std::isfinite(ticks) && ticks > 0 && ticks <= kMaxTicks;
}

using Rows = std::map<std::wstring, Json>;
Rows ReadRows(const Json& document) {
    Rows rows;
    for (const auto& row : document.Items()) {
        auto key = Lower(row["Key"].String());
        double ticks = row["UsedUtcTicks"].Number();
        if (!Valid(key, ticks)) {
            continue;
        }
        auto found = rows.find(key);
        if (found == rows.end() || found->second["UsedUtcTicks"].Number() < ticks) {
            rows[key] = row;
        }
    }
    return rows;
}

Json Sorted(const Rows& rows) {
    std::vector<Json> ordered;
    for (const auto& [key, row] : rows) {
        ordered.push_back(row);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const Json& a, const Json& b) {
        return a["UsedUtcTicks"].Number() > b["UsedUtcTicks"].Number();
    });
    Json result = Json::Array();
    for (size_t i = 0; i < std::min(kHistoryLimit, ordered.size()); ++i) {
        result.Push(std::move(ordered[i]));
    }
    return result;
}

bool Load(Json& document) {
    return data::Writable() && data::Load(L"recent-apps.json", document) &&
           (document.IsNull() || document.Type() == Json::Kind::Array);
}

void Put(Rows& rows, const std::wstring& key, double ticks) {
    Json& row = rows[Lower(key)];
    row.Set("Key", Json::Of(key));
    row.Set("UsedUtcTicks", Json::Of(ticks));
}

bool Executable(const std::wstring& path) {
    // Search must not wait for disconnected network or removable drives.
    if (path.size() < 3 || path[1] != L':') {
        return false;
    }
    const std::wstring root = path.substr(0, 3);
    if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) {
        return false;
    }
    std::error_code error;
    return Lower(std::filesystem::path(path).extension().wstring()) == L".exe" && std::filesystem::is_regular_file(path, error);
}

std::wstring ResolveKnownPath(const std::wstring& id) {
    if (id.size() < 40 || id[0] != L'{') return {};
    const size_t close = id.find(L'}');
    if (close == std::wstring::npos || close + 1 >= id.size() || id[close + 1] != L'\\') return {};
    GUID folderId{};
    if (FAILED(CLSIDFromString(id.substr(0, close + 1).c_str(), &folderId))) return {};
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, 0, nullptr, &base)) || !base) return {};
    std::wstring resolved = std::wstring(base) + id.substr(close + 1);
    CoTaskMemFree(base);
    return Lower(resolved);
}

void Include(std::vector<CatalogApp>& catalog, const std::wstring& key, const std::wstring& executable) {
    if (key.empty()) return;
    const std::wstring lowerKey = Lower(key);
    const std::wstring lowerExe = Lower(executable);
    const std::wstring stem = executable.empty() ? key : std::filesystem::path(executable).stem().wstring();
    const std::wstring lowerStem = Lower(stem);
    for (auto& existing : catalog) {
        const std::wstring existingId = Lower(existing.appId);
        if (existingId == lowerKey) return;
        if (!lowerExe.empty() && !existing.launchTarget.empty() && Lower(existing.launchTarget) == lowerExe) return;
        if (!lowerExe.empty() && ResolveKnownPath(existing.appId) == lowerExe) {
            if (existing.launchTarget.empty() && Executable(executable)) existing.launchTarget = executable;
            return;
        }
        if (!lowerStem.empty() && Lower(existing.name) == lowerStem) {
            if (existing.launchTarget.empty() && Executable(executable)) existing.launchTarget = executable;
            return;
        }
    }
    CatalogApp app;
    app.appId = key;
    app.launchTarget = lowerKey == lowerExe ? executable : L"";
    app.name = stem;
    app.search = app.name + searchtext::Aliases(app.name, key);
    catalog.push_back(std::move(app));
}
// Existing resolved pin data identifies a registered app and its executable as the same app.
// Use exact paths, never a filename guess that would merge different installed versions.
std::map<std::wstring, std::wstring> Aliases(const std::vector<CatalogApp>& catalog) {
    std::map<std::wstring, std::wstring> aliases;
    std::set<std::wstring> known;
    for (const auto& app : catalog) {
        known.insert(Lower(app.appId));
    }
    std::function<void(const Json&, int)> scan = [&](const Json& list, int depth) {
        if (depth > 16) {
            return;
        }
        for (const auto& row : list.Items()) {
            const auto id = row["AppID"].String(), executable = row["Executable"].String();
            if (!executable.empty() && known.count(Lower(id))) {
                aliases[Lower(executable)] = id;
            }
            scan(row["Children"], depth + 1);
        }
    };
    Json cache, pins, start;
    data::Load(L"startup-dock-cache.json", cache);
    data::Load(L"dock-pins.json", pins);
    data::Load(L"start-pins.json", start);
    scan(cache["Pins"], 0);
    scan(pins, 0);
    scan(start, 0);
    // File Explorer opened by its program (the dock's explorer.exe pin, an Explorer window) is the catalog's File
    // Explorer, not a second app with the program's old icon.
    if (known.count(L"microsoft.windows.explorer")) {
        wchar_t windows[MAX_PATH]{};
        if (GetWindowsDirectoryW(windows, MAX_PATH)) aliases[Lower(std::wstring(windows) + L"\\explorer.exe")] = L"Microsoft.Windows.Explorer";
        aliases[L"c:\\windows\\explorer.exe"] = L"Microsoft.Windows.Explorer";
    }
    return aliases;
}
}  // namespace

bool Record(const std::wstring& key, double ticks) {
    std::lock_guard lock(historyLock);
    Json document;
    if (!Load(document)) {
        return false;
    }
    Rows rows = ReadRows(document);
    if (ticks == 0) {
        FILETIME time;
        GetSystemTimeAsFileTime(&time);
        ticks = double((ULONGLONG(time.dwHighDateTime) << 32) | time.dwLowDateTime) + kFileTimeEpoch;
        // Preserve observed launch order even during a system-clock correction or sub-millisecond burst.
        for (const auto& [id, row] : rows) {
            ticks = std::max(ticks, row["UsedUtcTicks"].Number() + 1024);
        }
    }
    if (!Valid(key, ticks)) {
        return false;
    }
    Put(rows, key, ticks);
    return data::Save(L"recent-apps.json", Sorted(rows));
}

static void NormalizeRecentAlias(auto& aliases, bool& changed, auto& canonical, auto& key, auto& row) {
    auto alias = aliases.find(key);
    const auto id = alias == aliases.end() ? row["Key"].String() : alias->second;
    const auto normalized = Lower(id);
    changed = changed || normalized != key;
    auto found = canonical.find(normalized);
    if (found == canonical.end() || found->second["UsedUtcTicks"].Number() < row["UsedUtcTicks"].Number()) {
        Json saved = row;
        saved.Set("Key", Json::Of(id));
        canonical[normalized] = std::move(saved);
    }
}

void Prepare(std::vector<CatalogApp>& catalog, const std::vector<AppWindow>& running) {
    std::lock_guard lock(historyLock);
    Json document;
    const bool writable = Load(document);
    if (!writable) {
        data::Load(L"recent-apps.json", document);
    }
    Rows rows = ReadRows(document);
    const auto aliases = Aliases(catalog);
    bool changed = false;
    Rows canonical;
    for (const auto& [key, row] : rows) {
        NormalizeRecentAlias(aliases, changed, canonical, key, row);
    }
    rows = std::move(canonical);
    for (const auto& app : running) {
        const auto alias = aliases.find(Lower(app.executable));
        const auto key = alias == aliases.end() ? Key(app) : alias->second;
        if (key.empty()) {
            continue;
        }
        Include(catalog, key, app.executable);
        double ticks = double(app.started) + kFileTimeEpoch;
        auto found = rows.find(Lower(key));
        if (app.started && Valid(key, ticks) && (found == rows.end() || ticks > found->second["UsedUtcTicks"].Number())) {
            Put(rows, key, ticks);
            changed = true;
        }
    }
    for (const auto& [key, row] : rows) {
        const auto saved = row["Key"].String();
        if (Executable(saved)) {
            Include(catalog, saved, saved);
        }
    }
    if (changed && writable) {
        data::Save(L"recent-apps.json", Sorted(rows));
    }
}

std::vector<const CatalogApp*> Recommend(const std::vector<CatalogApp>& catalog, size_t limit) {
    std::lock_guard lock(historyLock);
    Json document;
    data::Load(L"recent-apps.json", document);
    const Json ordered = Sorted(ReadRows(document));
    std::vector<const CatalogApp*> result;
    std::set<std::wstring> seen, seenNames;
    limit = std::min(limit, kRecommendationLimit);
    if (!limit) {
        return result;
    }
    for (const auto& row : ordered.Items()) {
        auto key = Lower(row["Key"].String());
        for (const auto& app : catalog) {
            if (Lower(app.appId) == key && seen.insert(key).second && seenNames.insert(Lower(app.name)).second) {
                result.push_back(&app);
                break;
            }
        }
        if (result.size() >= limit) {
            break;
        }
    }
    return result;
}

}  // namespace otb::recent
