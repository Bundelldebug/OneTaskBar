#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/Json.h"
#include "shell/Pins.h"

namespace otb {

// Changes to the C# app's data files (owner's decision, 2026-11-29: the same files, but only while the C# OneTaskBar.exe
// is not running, since it keeps them in memory and would write over them). Every change reads the file again, refuses
// one that exists but does not parse (never writing back a damaged or half-read file), and replaces it atomically. The
// formats are the C# stores': Catalog.SetPinned (dock-pins.json), StartPinStore.Set (start-pins.json, at most 120 apps)
// and Preferences.SetHiddenApp (settings.json HiddenApps).
namespace data {

// The C# app is not running, so its files may be changed.
bool Writable();
// The C# desktop app is running (its instance mutex; its administrator helper, also OneTaskBar.exe, does not count).
bool CSharpRunning();
// The file in the data folder; false when it exists but is not valid JSON (`value` is then Null). Missing: true, Null.
bool Load(const std::wstring& name, Json& value);
// Writes through a temporary file and a replacing move. Refused while the C# app runs.
bool Save(const std::wstring& name, const Json& value);

struct AppRef {
    std::wstring key, name, appId, target, executable;
};

// Dock pin (Catalog.SetPinned + the resolved list in startup-dock-cache.json, which the C# app rebuilds when it sees
// dock-pins.json changed).
bool SetDockPinned(const AppRef& app, bool pinned);
// layout.json "dock.apps" after the visible apps `before` were rearranged to `after` (C# LayoutStore.Move): keys of apps
// not shown now keep their places.
bool SetDockOrder(const std::vector<std::wstring>& before, const std::vector<std::wstring>& after);
bool StartPinned(const AppRef& app);
bool SetStartPinned(const AppRef& app, bool pinned);
bool HiddenApp(const std::wstring& key);
std::vector<std::wstring> HiddenApps();
bool SetHiddenApp(const std::wstring& key, bool hidden);
// A switch in settings.json (Preferences), written only when the file was read whole.
bool SetPreference(const std::string& name, bool value);
// A numeric preference (UIVersion).
bool SetPreferenceNumber(const std::string& name, int value);
// DockStatusItems: adds or removes one status capsule shortcut; a fifth pushes the oldest out.
bool SetStatusItem(const std::wstring& key, bool shown);
// Any other change to settings.json: `change` edits the object read from the file.
bool EditPreferences(const std::function<void(Json&)>& change);

// Folders of start-pins.json or apps-layout.json (`file`), as StartPinStore: CreateFolder puts an app into a new
// "폴더" (its key, or empty); RenameFolder trims, drops control characters and keeps 48; ExtractFromFolder puts the app
// right after its folder (an emptied folder goes); DissolveFolder puts the apps in its place; CombineInFolder adds an
// app to a folder or makes a new "폴더" of two apps.
std::wstring FolderName(const std::wstring& value);
std::wstring CreateFolder(const std::wstring& file, const std::wstring& appKey);
bool RenameFolder(const std::wstring& file, const std::wstring& folder, const std::wstring& name);
bool ExtractFromFolder(const std::wstring& file, const std::wstring& key);
bool DissolveFolder(const std::wstring& file, const std::wstring& key);
bool CombineInFolder(const std::wstring& file, const std::wstring& source, const std::wstring& target);
// Move / MoveWithin: `source` before or after `target`, in the folder `folder` (empty: the top level).
bool MoveTile(const std::wstring& file, const std::wstring& folder, const std::wstring& source, const std::wstring& target, bool after);

// Catalog.ReadCached's file: apps.json, rewritten only when the installed apps differ from it.
bool SaveCatalog(const std::vector<std::pair<std::wstring, std::wstring>>& nameAndId);
// StartPinStore.Reconcile for apps-layout.json: apps that are gone leave (emptied folders too), new ones join at the
// end. Nothing is removed when the list read is less than half of what the screen holds.
bool ReconcileAppScreen(const std::vector<AppRef>& installed);
// ApplyAutoFolders / ApplyWindowsFolders: dissolves the folders whose key starts with `prefix`, then, when `enabled`,
// gathers the loose apps that `groupOf` names the same group (at least `minimum` of them) into one.
bool ApplyGroups(const std::wstring& prefix, const std::function<std::wstring(const std::wstring& key)>& groupOf, bool enabled, int minimum);

}  // namespace data

}  // namespace otb
