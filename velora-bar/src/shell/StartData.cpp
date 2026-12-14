#include "shell/StartData.h"
#include "shell/Icons.h"

#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cwctype>
#include <map>

#include "core/Com.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"

namespace otb {

namespace {

StartTile ReadTile(const Json& node) {
    StartTile tile;
    tile.key = node["Key"].String();
    tile.name = node["Name"].String();
    tile.appId = node["AppID"].String();
    tile.target = node["Target"].String();
    tile.executable = node["Executable"].String();
    for (const auto& child : node["Children"].Items()) tile.children.push_back(ReadTile(child));
    return tile;
}

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

bool Local(const std::wstring& path) {
    return path.size() > 3 && std::iswalpha(path[0]) && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
}

bool Inside(const std::wstring& file, const std::wstring& folder) {
    if (folder.empty()) return false;
    std::wstring prefix = Lower(folder);
    while (!prefix.empty() && prefix.back() == L'\\') prefix.pop_back();
    prefix += L'\\';
    return Lower(file).rfind(prefix, 0) == 0;
}

DWORD ReadDword(HKEY hive, const wchar_t* path, const wchar_t* name, DWORD fallback) {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(hive, path, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return fallback;
    return value;
}

bool TrackingEnabled() {
    if (ReadDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"Start_TrackDocs", 1) == 0)
        return false;
    for (HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
        for (const wchar_t* name : {L"NoRecentDocsHistory", L"NoRecentDocsMenu"})
            if (ReadDword(hive, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", name, 0) != 0) return false;
    return true;
}

// The shortcut's stored path, without resolving a missing target or running anything (Native.ShortcutTarget).
std::wstring ShortcutTarget(const std::wstring& link) {
    Com<IShellLinkW> shell;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, shell.PutVoid()))) return {};
    Com<IPersistFile> file;
    if (FAILED(shell->QueryInterface(IID_IPersistFile, file.PutVoid())) || FAILED(file->Load(link.c_str(), STGM_READ))) return {};
    wchar_t path[MAX_PATH * 2] = L"";
    if (FAILED(shell->GetPath(path, ARRAYSIZE(path), nullptr, SLGP_RAWPATH))) return {};
    wchar_t expanded[MAX_PATH * 2] = L"";
    if (ExpandEnvironmentStringsW(path, expanded, ARRAYSIZE(expanded))) return expanded;
    return path;
}

}  // namespace

bool AppsFolderId(const std::wstring& id) {
    // An AppUserModelID, or a known-folder path such as "{1AC14E77-...}\WindowsPowerShell\v1.0\powershell.exe": both
    // name items in shell:AppsFolder. A drive path does not.
    return !id.empty() && (id.find(L'\\') == std::wstring::npos || id.front() == L'{');
}

std::wstring StartTile::IconSource() const {
    if (AppsFolderId(appId)) return L"shell:AppsFolder\\" + appId;
    if (!target.empty()) return Icons::ResolveUpdatedPath(target);
    if (!executable.empty()) return Icons::ResolveUpdatedPath(executable);
    return appId;
}

namespace {
std::vector<StartTile> LoadTree(const wchar_t* file) {
    std::vector<StartTile> tiles;
    // Keep the document alive for the loop: a range-for over a temporary's Items() would read freed memory.
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\" + file);
    for (const auto& node : document.Items()) {
        auto tile = ReadTile(node);
        if (!tile.key.empty()) tiles.push_back(std::move(tile));
    }
    return tiles;
}
}  // namespace

std::vector<StartTile> LoadAppScreen() { return LoadTree(L"apps-layout.json"); }

std::map<std::wstring, std::wstring> LoadCatalogNames() {
    std::map<std::wstring, std::wstring> names;
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
    for (const auto& row : document.Items()) {
        std::wstring id = row["AppID"].String(), name = row["Name"].String();
        if (!id.empty() && !name.empty() && !names.count(Lower(id))) names[Lower(id)] = name;
    }
    return names;
}

std::wstring CatalogName(const std::map<std::wstring, std::wstring>& names, const StartTile& tile) {
    auto found = names.find(Lower(tile.key));
    if (found == names.end()) found = names.find(Lower(tile.appId));
    return found != names.end() ? found->second : tile.name;
}

std::vector<StartTile> LoadStartTiles() {
    std::vector<StartTile> tiles;
    // Keep the document alive for the loop: a range-for over a temporary's Items() would read freed memory.
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\start-pins.json");
    for (const auto& node : document.Items()) {
        auto tile = ReadTile(node);
        if (!tile.key.empty()) tiles.push_back(std::move(tile));
    }
    return tiles;
}

namespace {
struct RecentLink {
    std::wstring path;
    FILETIME written;
};
}

static std::vector<RecentItem> ResolveRecentLinks(int& limit, auto& result, auto& links) {
    std::sort(links.begin(), links.end(), [](const RecentLink& a, const RecentLink& b) { return CompareFileTime(&a.written, &b.written) > 0; });
    if (links.size() > 192) links.resize(192);
    std::wstring data = LegacyDataFolder();
    std::wstring root = data.substr(0, data.find_last_of(L'\\'));
    std::map<std::wstring, size_t> seen;
    ULONGLONG started = GetTickCount64();
    for (const auto& link : links) {
        if (GetTickCount64() - started > 700 || int(result.size()) >= limit) break;
        std::wstring target = ShortcutTarget(link.path);
        if (!Local(target) || !Local(link.path)) continue;
        wchar_t full[MAX_PATH * 2];
        if (!GetFullPathNameW(target.c_str(), ARRAYSIZE(full), full, nullptr)) continue;
        std::wstring path = full;
        std::wstring lower = Lower(path);
        auto dot = lower.find_last_of(L'.');
        std::wstring extension = dot == std::wstring::npos ? L"" : lower.substr(dot);
        if (extension == L".exe" || extension == L".lnk" || Inside(path, data) || Inside(path, root)) continue;
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_DIRECTORY)))
            continue;
        if (seen.count(lower)) continue;  // links are newest first, so the first one is the latest
        seen[lower] = result.size();
        RecentItem item;
        item.path = path;
        item.name = path.substr(path.find_last_of(L"\\/") + 1);
        item.time = link.written;
        result.push_back(std::move(item));
    }
    return result;
}

std::vector<RecentItem> ReadRecentItems(int limit) {
    std::vector<RecentItem> result;
    if (limit <= 0 || !TrackingEnabled()) return result;
    wchar_t* folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &folder))) return result;
    std::wstring recent = folder;
    CoTaskMemFree(folder);
    std::vector<RecentLink> links;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((recent + L"\\*.lnk").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return result;
    do {
        links.push_back(RecentLink{recent + L"\\" + found.cFileName, found.ftLastWriteTime});
    } while (links.size() < 2048 && FindNextFileW(search, &found));
    FindClose(search);
    return ResolveRecentLinks(limit, result, links);
}

}  // namespace otb
