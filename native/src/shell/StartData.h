#pragma once
#include <windows.h>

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
};

// True for ids that name an item in shell:AppsFolder (AppUserModelIDs and known-folder paths).
bool AppsFolderId(const std::wstring& id);

std::vector<StartTile> LoadStartTiles();

// A document Windows recorded in the user's Recent folder (StartRecentFeed in C#): the newest 24, documents only.
struct RecentItem {
    std::wstring path, name;
    FILETIME time{};  // when the Recent link was written (UTC)
};

// Empty when the user turned document tracking off (Start_TrackDocs = 0 or a NoRecentDocs policy).
std::vector<RecentItem> ReadRecentItems(int limit = 24);

}  // namespace otb
