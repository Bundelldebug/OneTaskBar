#include "search/SearchData.h"
#include "search/RecentApps.h"

#include "shell/DataStore.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <deque>
#include <regex>
#include <set>

#include "core/Json.h"
#include "core/Log.h"
#include "search/SearchText.h"
#include "search/WindowsIndex.h"
#include "shell/Pins.h"

namespace otb {

namespace {

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

// LauncherSearch.IsPicture.
bool Picture(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    std::wstring extension = Lower(dot == std::wstring::npos ? std::wstring() : name.substr(dot));
    return extension == L".png" || extension == L".jpg" || extension == L".jpeg" || extension == L".bmp";
}

std::wstring Trim(const std::wstring& text) {
    size_t first = text.find_first_not_of(L" \t"), last = text.find_last_not_of(L" \t");
    return first == std::wstring::npos ? L"" : text.substr(first, last - first + 1);
}

std::wstring FileStem(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

int CompareNames(const std::wstring& a, const std::wstring& b) {
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a.c_str(), int(a.size()), b.c_str(), int(b.size()), nullptr, nullptr, 0);
}

std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    wchar_t* path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path) result = path;
    CoTaskMemFree(path);
    return result;
}

}  // namespace

std::wstring Strip32Suffix(const std::wstring& lowerName) {
    for (const wchar_t* suffix : {L" (x86)", L"(x86)", L" (32비트)", L"(32비트)", L" (32-bit)", L"(32-bit)"}) {
        const size_t len = wcslen(suffix);
        if (lowerName.size() > len && lowerName.compare(lowerName.size() - len, len, suffix) == 0)
            return Trim(lowerName.substr(0, lowerName.size() - len));
    }
    return {};
}

std::vector<CatalogApp> LoadCatalog() {
    std::vector<CatalogApp> apps;
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
    std::set<std::wstring> seenId, seenName;
    for (const auto& row : document.Items()) {
        CatalogApp app;
        app.name = Trim(row["Name"].String());
        app.appId = row["AppID"].String();
        const std::wstring lowerId = Lower(app.appId);
        const std::wstring lowerName = Lower(app.name);
        if (app.name.empty() || app.appId.empty() || !seenId.insert(lowerId).second) continue;
        // Deduplicate identical display names (e.g. duplicate Google / Samsung Music shortcuts in apps.json).
        if (!seenName.insert(lowerName).second) continue;
        // LauncherSearch.Aliases: the name, plus Korean spellings of English names found in the name, the AppID or the
        // executable's name.
        app.search = app.name + searchtext::Aliases(app.name, app.appId + L" " + FileStem(app.appId));
        apps.push_back(std::move(app));
    }
    return apps;
}

std::vector<const CatalogApp*> MatchApps(const std::vector<CatalogApp>& apps, const std::wstring& query) {
    std::vector<const CatalogApp*> found;
    std::set<std::wstring> names;
    for (const auto& app : apps) {
        if (!searchtext::Matches(app.search, query)) continue;
        const std::wstring lowerName = Lower(Trim(app.name));
        if (names.insert(lowerName).second) found.push_back(&app);
    }
    // Hide redundant SysWOW64 (x86)/(32비트) duplicates when their 64-bit twin is also matched,
    // unless the user explicitly queried for x86 / 32.
    const std::wstring lowerQuery = Lower(query);
    const bool wants32 = lowerQuery.find(L"x86") != std::wstring::npos || lowerQuery.find(L"32") != std::wstring::npos;
    if (!wants32) {
        found.erase(std::remove_if(found.begin(), found.end(), [&](const CatalogApp* app) {
            const std::wstring base = Strip32Suffix(Lower(Trim(app->name)));
            if (base.empty()) return false;
            return names.count(base) > 0 || names.count(base + L" (64비트)") > 0 || names.count(base + L"(64비트)") > 0 ||
                   names.count(base + L" (64-bit)") > 0 || names.count(base + L"(64-bit)") > 0;
        }), found.end());
    }
    std::wstring folded = searchtext::Fold(query);
    auto rank = [&](const CatalogApp* app) {
        std::wstring name = searchtext::Fold(app->name);
        return name == folded ? 0 : name.rfind(folded, 0) == 0 ? 1 : 2;
    };
    std::stable_sort(found.begin(), found.end(), [&](const CatalogApp* a, const CatalogApp* b) {
        int ra = rank(a), rb = rank(b);
        if (ra != rb) return ra < rb;
        return CompareNames(a->name, b->name) == CSTR_LESS_THAN;
    });
    if (found.size() > 40) found.resize(40);
    return found;
}

std::vector<const CatalogApp*> RecommendApps(const std::vector<CatalogApp>& apps, size_t count) {
    return recent::Recommend(apps, count);
}

SearchHistory::SearchHistory() {
    Json saved;
    data::Load(L"search-history.json", saved);
    for (const auto& item : saved.Items()) {
        std::wstring value = Trim(item.String());
        if (value.empty()) continue;
        bool dup = std::any_of(items.begin(), items.end(), [&](const std::wstring& v) { return CompareNames(v, value) == CSTR_EQUAL; });
        if (!dup) items.push_back(value);
        if (items.size() >= 10) break;
    }
}

void SearchHistory::Add(const std::wstring& raw) {
    std::wstring query = Trim(raw);
    if (query.empty() || query.size() > 120) return;
    // saved once (it used to be saved by the removal first, then again).
    items.erase(std::remove_if(items.begin(), items.end(), [&](const std::wstring& v) { return CompareNames(v, query) == CSTR_EQUAL; }), items.end());
    items.insert(items.begin(), query);
    if (items.size() > 10) items.resize(10);
    Save();
}

void SearchHistory::Remove(const std::wstring& query) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const std::wstring& v) { return CompareNames(v, query) == CSTR_EQUAL; }), items.end());
    Save();
}

void SearchHistory::Clear() {
    items.clear();
    Save();
}

void SearchHistory::Save() const {
    // A file that exists but does not parse is left alone.
    Json current;
    if (!data::Load(L"search-history.json", current)) return;
    Json list = Json::Array();
    for (const auto& item : items) list.Push(Json::Of(item));
    data::Save(L"search-history.json", list);
}

static std::vector<FoundFile> AddMatchingFile(auto& cancelled, auto& result, std::wstring& query, std::wstring&) {
    std::deque<std::pair<std::wstring, int>> queue;
    std::set<std::wstring> seen;
    for (const auto& path : {KnownFolder(FOLDERID_Desktop), KnownFolder(FOLDERID_Documents), KnownFolder(FOLDERID_Pictures), KnownFolder(FOLDERID_Downloads)})
        if (!path.empty() && seen.insert(Lower(path)).second && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) queue.emplace_back(path, 0);
    std::set<std::wstring> visited, added;
    auto start = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count(); };
    int examined = 0;
    while (!queue.empty() && result.size() < 24 && examined < 6500 && elapsed() < 900) {
        if (cancelled) return {};
        auto [folder, depth] = queue.front();
        queue.pop_front();
        if (!visited.insert(Lower(folder)).second) continue;
        WIN32_FIND_DATAW found;
        HANDLE search = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (search == INVALID_HANDLE_VALUE) continue;
        do {
            if (cancelled) {
                FindClose(search);
                return {};
            }
            std::wstring name = found.cFileName;
            if (name == L"." || name == L"..") continue;
            if (++examined > 6500 || elapsed() >= 900 || result.size() >= 24) break;
            if (found.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            std::wstring path = folder + L"\\" + name;
            bool directory = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (searchtext::Matches(name, query) && added.insert(Lower(path)).second) {
                result.push_back(FoundFile{name, path, directory, !directory && Picture(name)});
            }
            if (directory && depth < 3) queue.emplace_back(path, depth + 1);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    return result;
}

static std::vector<FoundFile> Matches(const std::wstring& raw, const std::atomic<bool>& cancelled) {
    std::vector<FoundFile> result;
    std::wstring query = Trim(raw);
    if (query.empty() || query.size() > 120) return result;
    std::wstring home = KnownFolder(FOLDERID_Profile);
    // The Windows Search index first; the walk over the usual folders only when it gives nothing.
    {
        HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::wstring prefix = Lower(home) + L"\\";
        std::set<std::wstring> listed;
        for (const auto& path : IndexedFiles(searchtext::Variants(query), home, cancelled)) {
            if (Lower(path).rfind(prefix, 0) != 0 || !listed.insert(Lower(path)).second) continue;
            DWORD attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) continue;
            std::wstring name = path.substr(path.find_last_of(L'\\') + 1);
            bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            result.push_back(FoundFile{name, path, directory, !directory && Picture(name)});
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
        Log("search", "index " + std::to_string(result.size()));
        if (cancelled) return {};
        if (!result.empty()) return result;
    }
    return AddMatchingFile(cancelled, result, query, home);
}

std::vector<FoundFile> FindFiles(const std::wstring& raw, const std::atomic<bool>& cancelled) {
    std::vector<FoundFile> found;
    if (otb_file_list_asked(raw.data(), raw.size())) {
        for (auto& path : rust::Parted(otb_file_list(raw.data(), raw.size()))) {
            FoundFile file;
            file.name = path.substr(path.find_last_of(L'\\') + 1);
            file.path = std::move(path);
            found.push_back(std::move(file));
        }
    } else {
        found = Matches(raw, cancelled);
    }
    for (FoundFile& file : found)
        if (!cancelled) file.facts = otb_file_facts(file.path.data(), file.path.size());
    return found;
}

bool LooksLikeSite(const std::wstring& raw) {
    std::wstring text = Trim(raw);
    if (text.find(L' ') != std::wstring::npos) return false;
    static const std::wregex site(LR"(^(https?://)?([a-z0-9-]+\.)+[a-z]{2,}(:\d+)?(/\S*)?$)", std::regex::icase);
    return std::regex_match(text, site);
}

std::wstring WebAddress(const std::wstring& raw) {
    std::wstring text = Trim(raw);
    if (LooksLikeSite(text)) return Lower(text).rfind(L"http", 0) == 0 ? text : L"https://" + text;
    // Uri.EscapeDataString: UTF-8, everything but unreserved characters percent-encoded.
    std::string utf8 = Narrow(text), escaped;
    const char* hex = "0123456789ABCDEF";
    for (unsigned char c : utf8) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped += char(c);
        } else {
            escaped += '%';
            escaped += hex[c >> 4];
            escaped += hex[c & 15];
        }
    }
    return L"https://www.google.com/search?q=" + Widen(escaped);
}

}  // namespace otb
