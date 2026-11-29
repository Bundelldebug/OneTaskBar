#pragma once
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
bool StartPinned(const AppRef& app);
bool SetStartPinned(const AppRef& app, bool pinned);
bool HiddenApp(const std::wstring& key);
std::vector<std::wstring> HiddenApps();
bool SetHiddenApp(const std::wstring& key, bool hidden);

}  // namespace data

}  // namespace otb
