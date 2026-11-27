#pragma once
#include <windows.h>

#include <map>
#include <string>
#include <vector>

namespace otb {

// One Start pin as the C# StartPinStore keeps it in Data\start-pins.json: an app (AppUserModelID or target), or a
// folder of apps (Children).
struct StartTile {
    std::wstring key, name, appId, target, executable;
    std::vector<StartTile> children;
    bool Folder() const { return !children.empty(); }
    // What the shell image factory takes for the icon.
    std::wstring IconSource() const;
    // The C# AppIconTheme.Identity: AppID, else target, else executable.
    std::wstring Identity() const { return !appId.empty() ? appId : !target.empty() ? target : executable; }
};

// True for ids that name an item in shell:AppsFolder (AppUserModelIDs and known-folder paths).
bool AppsFolderId(const std::wstring& id);

std::vector<StartTile> LoadStartTiles();
// The all-apps screen as the C# AppScreen store keeps it (Datapps-layout.json): apps and folders in the user's order.
std::vector<StartTile> LoadAppScreen();
// App names from the C# catalog (Datapps.json, what Get-StartApps returned), by AppID; the menus show these.
std::map<std::wstring, std::wstring> LoadCatalogNames();
// The name the C# menus show for a tile: the catalog's, by key or AppID, else the stored one.
std::wstring CatalogName(const std::map<std::wstring, std::wstring>& names, const StartTile& tile);

// A document Windows recorded in the user's Recent folder (StartRecentFeed in C#): the newest 24, documents only.
struct RecentItem {
    std::wstring path, name;
    FILETIME time{};  // when the Recent link was written (UTC)
};

// Empty when the user turned document tracking off (Start_TrackDocs = 0 or a NoRecentDocs policy).
std::vector<RecentItem> ReadRecentItems(int limit = 24);

}  // namespace otb
