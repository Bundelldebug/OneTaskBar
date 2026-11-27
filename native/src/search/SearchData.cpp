#include "search/SearchData.h"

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
#include "shell/Pins.h"

namespace otb {

namespace {

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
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

std::wstring Escape(const std::wstring& text) {
    std::wstring out = L"\"";
    for (wchar_t c : text) {
        if (c == L'"' || c == L'\\') out += L'\\';
        out += c;
    }
    return out + L"\"";
}

}  // namespace

std::vector<CatalogApp> LoadCatalog() {
    std::vector<CatalogApp> apps;
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
    std::set<std::wstring> seen;
    for (const auto& row : document.Items()) {
        CatalogApp app;
        app.name = row["Name"].String();
        app.appId = row["AppID"].String();
        if (app.name.empty() || app.appId.empty() || !seen.insert(Lower(app.appId)).second) continue;
        // LauncherSearch.Aliases: the name, plus Korean spellings of English names found in the name, the AppID or the
        // executable's name.
        app.search = app.name + searchtext::Aliases(app.name, app.appId + L" " + FileStem(app.appId));
        apps.push_back(std::move(app));
    }
    return apps;
}

std::vector<const CatalogApp*> MatchApps(const std::vector<CatalogApp>& apps, const std::wstring& query) {
    std::vector<const CatalogApp*> found;
    for (const auto& app : apps)
        if (searchtext::Matches(app.search, query)) found.push_back(&app);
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
    struct Use {
        std::wstring key;
        double ticks;
    };
    std::vector<Use> uses;
    Json document = Json::ReadFile(LegacyDataFolder() + L"\\recent-apps.json");
    for (const auto& row : document.Items()) {
        std::wstring key = row["Key"].String();
        if (!key.empty()) uses.push_back(Use{Lower(key), row["UsedUtcTicks"].Number()});
    }
    std::stable_sort(uses.begin(), uses.end(), [](const Use& a, const Use& b) { return a.ticks > b.ticks; });
    std::vector<const CatalogApp*> result;
    for (const auto& use : uses) {
        for (const auto& app : apps)
            if (Lower(app.appId) == use.key && std::find(result.begin(), result.end(), &app) == result.end()) {
                result.push_back(&app);
                break;
            }
        if (result.size() >= count) break;
    }
    return result;
}

SearchHistory::SearchHistory() {
    file = DataFolder() + L"\\search-history.json";
    Json saved = Json::ReadFile(file);
    if (saved.Type() != Json::Kind::Array) saved = Json::ReadFile(LegacyDataFolder() + L"\\search-history.json");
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
    Remove(query);
    items.insert(items.begin(), query);
    if (items.size() > 10) items.resize(10);
    Save();
}

void SearchHistory::Remove(const std::wstring& query) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const std::wstring& v) { return CompareNames(v, query) == CSTR_EQUAL; }), items.end());
    Save();
}

void SearchHistory::Save() const {
    std::wstring json = L"[";
    for (size_t i = 0; i < items.size(); ++i) json += (i ? L"," : L"") + Escape(items[i]);
    json += L"]";
    std::string utf8 = Narrow(json);
    std::wstring temporary = file + L".tmp";
    HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(handle, utf8.data(), DWORD(utf8.size()), &written, nullptr);
    CloseHandle(handle);
    MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::vector<FoundFile> FindFiles(const std::wstring& raw, const std::atomic<bool>& cancelled) {
    std::vector<FoundFile> result;
    std::wstring query = Trim(raw);
    if (query.empty() || query.size() > 120) return result;
    std::wstring home = KnownFolder(FOLDERID_Profile);
    std::deque<std::pair<std::wstring, int>> queue;
    std::set<std::wstring> seen;
    for (const auto& path : {KnownFolder(FOLDERID_Desktop), KnownFolder(FOLDERID_Documents), KnownFolder(FOLDERID_Pictures), home + L"\\Downloads"})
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
                std::wstring extension = Lower(name.substr(name.find_last_of(L'.') == std::wstring::npos ? name.size() : name.find_last_of(L'.')));
                bool picture = !directory && (extension == L".png" || extension == L".jpg" || extension == L".jpeg" || extension == L".bmp");
                result.push_back(FoundFile{name, path, directory, picture});
            }
            if (directory && depth < 3) queue.emplace_back(path, depth + 1);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    return result;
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
