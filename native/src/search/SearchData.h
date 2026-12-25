#pragma once
#include <atomic>
#include <string>
#include <vector>
#include "core/RustFeatures.h"

namespace otb {

// An installed app as the C# catalog lists it (Data\apps.json: what Get-StartApps returned). Every AppID there names
// an item in shell:AppsFolder, which is how it is launched and how its icon is found.
struct CatalogApp {
    std::wstring name, appId;
    std::wstring search;  // name plus the Korean aliases, for matching
    std::wstring launchTarget;  // observed standalone executables are opened directly
    std::wstring Source() const {
        if (!launchTarget.empty()) return launchTarget;
        if (appId.size() > 2 && appId[1] == L':' && appId[2] == L'\\') return appId;
        return L"shell:AppsFolder\\" + appId;
    }
};

std::vector<CatalogApp> LoadCatalog();
// LauncherSearch.Apps: the apps matching the query, exact names first, then names that start with it, then by name;
// forty at most.
std::vector<const CatalogApp*> MatchApps(const std::vector<CatalogApp>& apps, const std::wstring& query);
// RecentAppUsage.Recommend: apps by the time they were last opened from the launcher (Data\recent-apps.json).
std::vector<const CatalogApp*> RecommendApps(const std::vector<CatalogApp>& apps, size_t count);

// The ten latest searches the user opened a result from (SearchHistory): the C# app's search-history.json, written
// only while that app is not running.
class SearchHistory {
public:
    SearchHistory();
    const std::vector<std::wstring>& Items() const { return items; }
    void Add(const std::wstring& query);
    void Remove(const std::wstring& query);
    void Clear();

private:
    void Save() const;
    std::vector<std::wstring> items;
};

// A file or folder found by name in the user's folders.
struct FoundFile {
    std::wstring name, path;
    bool folder = false, picture = false;
    OtbFileFacts facts{};
};

// LauncherSearch.Files' walk of Desktop, Documents, Pictures and Downloads (three levels, 6500 entries, 0.9 s, 24
// results at most), stopping early when `cancelled` turns true.
std::vector<FoundFile> FindFiles(const std::wstring& query, const std::atomic<bool>& cancelled);

// A typed address opens as it is; anything else becomes a Google search (LauncherSearch.WebAddress).
bool LooksLikeSite(const std::wstring& text);
std::wstring WebAddress(const std::wstring& text);

}  // namespace otb
