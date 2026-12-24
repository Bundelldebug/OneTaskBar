#include "shell/DataStore.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

#include "core/Log.h"

namespace otb {

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }

Json Text(const std::wstring& value) { return value.empty() ? Json() : Json::Of(value); }

// The C# rows: Key, Name, AppID, Target, Executable (null when empty).
Json Row(const data::AppRef& app) {
    Json row = Json::Object();
    row.Set("Key", Json::Of(app.key));
    row.Set("Name", Text(app.name));
    row.Set("AppID", Text(app.appId));
    row.Set("Target", Text(app.target));
    row.Set("Executable", Text(app.executable));
    return row;
}

bool IsFolder(const Json& node) { return !node["Children"].Items().empty(); }

// settings.json read whole; a PC that never had one (no C# app) starts from an empty object. An unreadable file is
// never replaced.
bool LoadSettings(Json& settings) {
    if (!data::Load(L"settings.json", settings)) return false;
    if (settings.IsNull() && GetFileAttributesW((LegacyDataFolder() + L"\\settings.json").c_str()) == INVALID_FILE_ATTRIBUTES)
        settings = Json::Object();
    return settings.Type() == Json::Kind::Object;
}

}  // namespace

bool data::CSharpRunning() {
    HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\OneTaskBar.Desktop");
    if (!mutex) return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(mutex);
    return true;
}

bool data::Writable() {
    // A copy of the data (tests) may always be changed.
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) > 0) return true;
    return !CSharpRunning();
}

bool data::Load(const std::wstring& name, Json& value) {
    std::wstring path = LegacyDataFolder() + L"\\" + name;
    value = Json();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    value = Json::ReadFile(path);
    if (value.IsNull()) {
        Log("data", "unreadable, not changed: " + Narrow(name));
        return false;
    }
    return true;
}

namespace data {
static bool WriteDataFile(const std::wstring& name, const Json& value, std::wstring& folder, std::wstring& path,
    std::wstring& temporary) {
    std::wstring backup = temporary + L".previous";
    CreateDirectoryW(folder.c_str(), nullptr);
    std::string text = value.Serialize();
    FILE* file = _wfopen(temporary.c_str(), L"wb");
    if (!file) return false;
    bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    written = std::fclose(file) == 0 && written;
    DWORD error = ERROR_SUCCESS;
    bool replaced = false;
    for (int attempt = 0; written && attempt < 4; ++attempt) {
        bool exists = GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        bool moved = exists ? ReplaceFileW(path.c_str(), temporary.c_str(), backup.c_str(), 0, nullptr, nullptr) != FALSE
                            : MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
        if (moved) {
            replaced = true;
            break;
        }
        error = GetLastError();
        if (attempt == 3 || (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_LOCK_VIOLATION &&
                             error != ERROR_UNABLE_TO_REMOVE_REPLACED))
            break;
        // Readers and scanners may hold a file briefly. Keep the old file intact until replacement succeeds.
        Sleep(7u << attempt);
    }
    if (!written || !replaced) {
        if (GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES &&
            !MoveFileExW(backup.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            Log("data", "original retained for recovery: " + Narrow(backup));
        DeleteFileW(temporary.c_str());
        Log("data", "write failed: " + Narrow(name) + ", error " + std::to_string(error));
        return false;
    }
    DeleteFileW(backup.c_str());
    Log("data", "saved " + Narrow(name));
    return true;
}
}  // namespace data

bool data::Save(const std::wstring& name, const Json& value) {
    if (!Writable()) {
        Log("data", "C# app running, not written: " + Narrow(name));
        return false;
    }
    std::wstring folder = LegacyDataFolder(), path = folder + L"\\" + name;
    std::wstring temporary = path + L".native-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                             std::to_wstring(GetCurrentThreadId()) + L".tmp";
    return WriteDataFile(name, value, folder, path, temporary);
}

bool data::SetDockPinned(const AppRef& app, bool pinned) {
    if (app.key.empty() || !Writable()) return false;
    Json rows, cache;
    if (!Load(L"dock-pins.json", rows) || !Load(L"startup-dock-cache.json", cache)) return false;
    // Catalog.SetPinned: the app's row replaced by one at the end, Hidden when unpinned.
    Json next = Json::Array();
    for (const auto& row : rows.Items())
        if (!Same(row["Key"].String(), app.key)) next.Push(row);
    Json row = Row(app);
    row.Set("Hidden", Json::Of(!pinned));
    next.Push(row);
    if (!Save(L"dock-pins.json", next)) return false;
    // The resolved list the docks start from: the app taken out, or added at the end.
    if (cache.Type() == Json::Kind::Object) {
        Json pins = Json::Array();
        for (const auto& pin : cache["Pins"].Items())
            if (!Same(pin["Key"].String(), app.key)) pins.Push(pin);
        if (pinned) {
            Json added = Row(app);
            added.Set("Hidden", Json::Of(false));
            pins.Push(added);
        }
        cache.Set("Pins", pins);
        Save(L"startup-dock-cache.json", cache);
    }
    return true;
}

bool data::SetDockOrder(const std::vector<std::wstring>& before, const std::vector<std::wstring>& after) {
    if (!Writable() || before.size() != after.size()) return false;
    auto same = [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; };
    if (std::equal(before.begin(), before.end(), after.begin(), same)) return false;
    Json layout;
    if (!Load(L"layout.json", layout)) return false;
    if (layout.Items().empty() && !layout.Has("dock.apps")) {
        // No file or an empty one: start an object, keeping nothing to lose.
        if (layout.IsNull()) layout = Json::Object();
    }
    auto contains = [&](const std::vector<std::wstring>& list, const std::wstring& key) {
        return std::any_of(list.begin(), list.end(), [&](const std::wstring& other) { return same(other, key); });
    };
    std::vector<std::wstring> all;
    for (const auto& item : layout["dock.apps"].Items())
        if (!item.String().empty() && !contains(all, item.String())) all.push_back(item.String());
    for (const auto& key : before)
        if (!contains(all, key)) all.push_back(key);
    size_t index = 0;
    Json merged = Json::Array();
    for (const auto& key : all) merged.Push(Json::Of(contains(before, key) && index < after.size() ? after[index++] : key));
    layout.Set("dock.apps", std::move(merged));
    return Save(L"layout.json", layout);
}

bool data::StartPinned(const AppRef& app) {
    Json list;
    Load(L"start-pins.json", list);
    for (const auto& node : list.Items()) {
        if (Same(node["Key"].String(), app.key)) return true;
        for (const auto& child : node["Children"].Items())
            if (Same(child["Key"].String(), app.key)) return true;
    }
    return false;
}

bool data::SetStartPinned(const AppRef& app, bool pinned) {
    if (app.key.empty() || !Writable()) return false;
    Json list;
    if (!Load(L"start-pins.json", list)) return false;
    // StartPinStore.Set: an app already pinned stays; otherwise it is removed everywhere (folders that empty go) and,
    // to pin, appended while there is room for 120.
    if (pinned && StartPinned(app)) return true;
    Json next = Json::Array();
    int leaves = 0;
    for (const auto& node : list.Items()) {
        if (IsFolder(node)) {
            Json folder = node;
            Json children = Json::Array();
            for (const auto& child : node["Children"].Items())
                if (!Same(child["Key"].String(), app.key)) children.Push(child);
            if (children.Items().empty()) continue;
            leaves += int(children.Items().size());
            folder.Set("Children", children);
            next.Push(folder);
        } else if (!Same(node["Key"].String(), app.key)) {
            ++leaves;
            next.Push(node);
        }
    }
    if (pinned) {
        if (leaves >= 120) return false;
        Json row = Row(app);
        row.Set("Children", Json());
        next.Push(row);
    }
    return Save(L"start-pins.json", next);
}

bool data::HiddenApp(const std::wstring& key) {
    Json settings;
    Load(L"settings.json", settings);
    for (const auto& item : settings["HiddenApps"].Items())
        if (Same(item.String(), key)) return true;
    return false;
}

bool data::SetPreference(const std::string& name, bool value) {
    if (name.empty() || !Writable()) return false;
    Json settings;
    if (!LoadSettings(settings)) return false;
    settings.Set(name, Json::Of(value));
    return Save(L"settings.json", settings);
}

bool data::SetPreferenceNumber(const std::string& name, int value) {
    if (name.empty() || !Writable()) return false;
    Json settings;
    if (!LoadSettings(settings)) return false;
    settings.Set(name, Json::Of(double(value)));
    return Save(L"settings.json", settings);
}

bool data::EditPreferences(const std::function<void(Json&)>& change) {
    if (!Writable()) return false;
    Json settings;
    if (!LoadSettings(settings)) return false;
    change(settings);
    return Save(L"settings.json", settings);
}

bool data::SetStatusItem(const std::wstring& key, bool shown) {
    if (key.empty() || !Writable()) return false;
    Json settings;
    if (!LoadSettings(settings)) return false;
    std::vector<std::wstring> keys;
    for (const auto& item : settings["DockStatusItems"].Items())
        if (item.String() != key && keys.size() < 4) keys.push_back(item.String());
    if (shown) {
        if (keys.size() == 4) keys.erase(keys.begin());
        keys.push_back(key);
    }
    Json list = Json::Array();
    for (const auto& item : keys) list.Push(Json::Of(item));
    settings.Set("DockStatusItems", list);
    return Save(L"settings.json", settings);
}

bool data::SetHiddenApp(const std::wstring& key, bool hidden) {
    if (key.empty() || !Writable()) return false;
    Json settings;
    // settings.json holds every preference: never write it unless it was read whole.
    if (!LoadSettings(settings)) return false;
    if (HiddenApp(key) == hidden) return true;
    Json list = Json::Array();
    for (const auto& item : settings["HiddenApps"].Items())
        if (!Same(item.String(), key)) list.Push(item);
    if (hidden) list.Push(Json::Of(key));
    settings.Set("HiddenApps", list);
    return Save(L"settings.json", settings);
}

}  // namespace otb

namespace otb {

std::vector<std::wstring> data::HiddenApps() {
    std::vector<std::wstring> keys;
    Json settings;
    Load(L"settings.json", settings);
    for (const auto& item : settings["HiddenApps"].Items())
        if (!item.String().empty()) keys.push_back(item.String());
    return keys;
}

namespace data {
static bool MoveTileInList(const std::wstring& source, const std::wstring& target, bool& after, const Json& rows,
    Json& next) {
    const auto& items = rows.Items();
    int old = -1, anchor = -1;
    for (int i = 0; i < int(items.size()); ++i) {
        if (Same(items[i]["Key"].String(), source)) old = i;
        if (Same(items[i]["Key"].String(), target)) anchor = i;
    }
    if (old < 0 || anchor < 0) return false;
    int index = anchor - (old < anchor ? 1 : 0) + (after ? 1 : 0);
    if (index == old) return false;
    std::vector<Json> order;
    for (int i = 0; i < int(items.size()); ++i)
        if (i != old) order.push_back(items[i]);
    order.insert(order.begin() + index, items[old]);
    next = Json::Array();
    for (const auto& row : order) next.Push(row);
    return true;
}
}  // namespace data

bool data::MoveTile(const std::wstring& file, const std::wstring& folder, const std::wstring& source, const std::wstring& target, bool after) {
    if (!Writable() || Same(source, target)) return false;
    Json list;
    if (!Load(file, list)) return false;
    // The rows with `source` moved beside `target`; false when either is missing or nothing would change.
    auto moved = [&](const Json& rows, Json& next) {
        return MoveTileInList(source, target, after, rows, next);
    };
    Json next;
    if (folder.empty()) {
        if (!moved(list, next)) return false;
        return Save(file, next);
    }
    next = Json::Array();
    bool changed = false;
    for (const auto& node : list.Items()) {
        Json children;
        if (!changed && IsFolder(node) && Same(node["Key"].String(), folder) && moved(node["Children"], children)) {
            Json copy = node;
            copy.Set("Children", children);
            next.Push(copy);
            changed = true;
        } else {
            next.Push(node);
        }
    }
    return changed && Save(file, next);
}

}  // namespace otb

namespace otb {

namespace {

// Uri.EscapeDataString of the upper-cased group name, as the C# folder keys.
std::wstring FolderKey(const std::wstring& prefix, std::wstring name) {
    CharUpperBuffW(name.data(), DWORD(name.size()));
    std::wstring key = prefix;
    for (char c : Narrow(name)) {
        unsigned char byte = static_cast<unsigned char>(c);
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_' || byte == '~') {
            key += wchar_t(byte);
        } else {
            wchar_t escaped[4];
            swprintf(escaped, 4, L"%%%02X", byte);
            key += escaped;
        }
    }
    return key;
}

std::wstring Lowered(std::wstring text) {
    CharLowerBuffW(text.data(), DWORD(text.size()));
    return text;
}

}  // namespace

bool data::SaveCatalog(const std::vector<std::pair<std::wstring, std::wstring>>& apps) {
    if (apps.empty() || !Writable()) return false;
    Json current;
    Load(L"apps.json", current);
    std::set<std::wstring> before, after;
    for (const auto& row : current.Items()) before.insert(row["AppID"].String() + L"\n" + row["Name"].String());
    for (const auto& app : apps) after.insert(app.second + L"\n" + app.first);
    if (before == after) return false;
    Json rows = Json::Array();
    for (const auto& app : apps) {
        Json row = Json::Object();
        row.Set("Name", Json::Of(app.first));
        row.Set("AppID", Json::Of(app.second));
        rows.Push(row);
    }
    return Save(L"apps.json", rows);
}

namespace data {
static bool DeadFixedPath(const std::wstring& path) {
    if (path.size() <= 3 || !iswalpha(path[0]) || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) return false;
    wchar_t root[4] = {path[0], L':', L'\\', L'\0'};
    if (GetDriveTypeW(root) != DRIVE_FIXED) return false;
    return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
}

static bool RefreshLeaf(Json& node, const AppRef& ref) {
    bool updated = false;
    if (!ref.name.empty() && node["Name"].String() != ref.name) {
        node.Set("Name", Text(ref.name));
        updated = true;
    }
    if (!ref.appId.empty() && node["AppID"].String() != ref.appId) {
        node.Set("AppID", Text(ref.appId));
        updated = true;
    }
    std::wstring curTarget = node["Target"].String();
    if ((!ref.target.empty() && curTarget != ref.target) || (ref.target.empty() && DeadFixedPath(curTarget))) {
        node.Set("Target", Text(ref.target));
        updated = true;
    }
    std::wstring curExe = node["Executable"].String();
    if ((!ref.executable.empty() && curExe != ref.executable) || (ref.executable.empty() && DeadFixedPath(curExe))) {
        node.Set("Executable", Text(ref.executable));
        updated = true;
    }
    return updated;
}

static bool ReconcileFolderChildren(auto& keepLeaf, Json& next, const Json& node) {
    if (IsFolder(node)) {
        Json children = Json::Array();
        for (const auto& child : node["Children"].Items()) {
            Json copy = child;
            if (keepLeaf(copy)) children.Push(std::move(copy));
        }
        if (children.Items().empty()) return true;
        Json folder = node;
        folder.Set("Children", children);
        next.Push(std::move(folder));
    } else {
        Json copy = node;
        if (keepLeaf(copy)) next.Push(std::move(copy));
    }
    return false;
}
}  // namespace data

bool data::ReconcileAppScreen(const std::vector<AppRef>& installed) {
    if (installed.empty() || !Writable()) return false;
    Json list;
    if (!Load(L"apps-layout.json", list)) return false;
    std::map<std::wstring, const AppRef*> byKey;
    std::set<std::wstring> known, present;
    for (const auto& app : installed) {
        std::wstring key = Lowered(app.key);
        known.insert(key);
        byKey.emplace(std::move(key), &app);
    }
    int leaves = 0;
    for (const auto& node : list.Items()) leaves += IsFolder(node) ? int(node["Children"].Items().size()) : 1;
    bool prune = int(known.size()) * 2 >= leaves;
    if (!prune) Log("data", "app list too short, nothing removed");
    bool changed = false;
    auto keepLeaf = [&](Json& node) {
        std::wstring key = Lowered(node["Key"].String());
        if (prune && !known.count(key)) {
            changed = true;
            return false;
        }
        if (!present.insert(key).second) {
            changed = true;
            return false;
        }
        auto found = byKey.find(key);
        if (found != byKey.end() && RefreshLeaf(node, *found->second)) changed = true;
        return true;
    };
    Json next = Json::Array();
    for (const auto& node : list.Items()) {
        if (ReconcileFolderChildren(keepLeaf, next, node)) continue;
    }
    for (const auto& app : installed) {
        if (!present.insert(Lowered(app.key)).second) continue;
        Json row = Row(app);
        row.Set("Children", Json());
        next.Push(row);
        changed = true;
    }
    return changed && Save(L"apps-layout.json", next);
}

namespace data {
static void BuildGroupedRows(const std::wstring& prefix, auto& groupOf, int& minimum, auto& rows) {
    std::vector<std::wstring> order;
    std::map<std::wstring, std::pair<std::wstring, std::vector<Json>>> groups;  // by lowered name
    std::vector<std::wstring> groupOfRow(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        if (IsFolder(rows[i])) continue;
        std::wstring name = groupOf(rows[i]["Key"].String());
        if (name.empty()) continue;
        std::wstring id = Lowered(name);
        if (!groups.count(id)) {
            groups[id].first = name;
            order.push_back(id);
        }
        groups[id].second.push_back(rows[i]);
        groupOfRow[i] = id;
    }
    std::vector<Json> next;
    std::set<std::wstring> placed;
    for (size_t i = 0; i < rows.size(); ++i) {
        const std::wstring& id = groupOfRow[i];
        if (id.empty() || int(groups[id].second.size()) < minimum) {
            next.push_back(rows[i]);
            continue;
        }
        if (!placed.insert(id).second) continue;
        Json children = Json::Array();
        for (const auto& child : groups[id].second) children.Push(child);
        Json folder = Json::Object();
        folder.Set("Key", Json::Of(FolderKey(prefix, groups[id].first)));
        folder.Set("Name", Json::Of(FolderName(groups[id].first)));
        folder.Set("AppID", Json());
        folder.Set("Target", Json());
        folder.Set("Executable", Json());
        folder.Set("Children", children);
        next.push_back(folder);
    }
    rows = std::move(next);
}
}  // namespace data

bool data::ApplyGroups(const std::wstring& prefix, const std::function<std::wstring(const std::wstring&)>& groupOf, bool enabled, int minimum) {
    if (!Writable()) return false;
    Json list;
    if (!Load(L"apps-layout.json", list) || list.Items().empty()) return false;
    // The old automatic folders give their apps back in place.
    std::vector<Json> rows;
    for (const auto& node : list.Items()) {
        if (IsFolder(node) && node["Key"].String().rfind(prefix, 0) == 0)
            for (const auto& child : node["Children"].Items()) rows.push_back(child);
        else
            rows.push_back(node);
    }
    if (enabled) {
        BuildGroupedRows(prefix, groupOf, minimum, rows);
    }
    Json result = Json::Array();
    for (auto& row : rows) result.Push(row);
    return result.Serialize() != list.Serialize() && Save(L"apps-layout.json", result);
}

}  // namespace otb
