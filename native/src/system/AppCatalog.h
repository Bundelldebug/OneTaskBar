#pragma once
#include <string>
#include <vector>

namespace otb {

// The installed apps (C# Catalog.Read: what Get-StartApps returns, the items of shell:AppsFolder) and what the app
// screen makes of them.
struct InstalledApp {
    std::wstring name, appId;
    std::wstring target;  // resolved live target path when known (desktop items)
    std::wstring folder;  // its folder in the Windows Start menu, if its shortcut lies in one
};

namespace catalog {

// True when a path is non-local, on a non-fixed drive, or exists on a fixed drive (including updated Squirrel siblings).
bool LiveTarget(const std::wstring& path);
// Reads shell:AppsFolder and the Start menu's shortcuts. Takes a few hundred milliseconds: call it on a worker thread
// with COM initialized. Empty when the folder could not be read.
std::vector<InstalledApp> Read();
// AppCategories.Kind: the automatic folder an app belongs in ("브라우저", "게임", ...), empty for none.
std::wstring Kind(const std::wstring& name, const std::wstring& key);

}  // namespace catalog

}  // namespace otb
