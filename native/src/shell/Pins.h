#pragma once
#include <string>
#include <vector>

namespace otb {

// One pinned app as the C# app stores it in Data\dock-pins.json: an AppUserModelID for packaged and Start-menu apps,
// a target (shortcut or executable) for the rest. Hidden pins are remembered but not shown.
struct Pin {
    std::wstring key, name, appId, target, executable;
    bool hidden = false;
    std::wstring Identity() const { return !appId.empty() ? appId : !target.empty() ? target : executable; }
};

// A folder or a file kept on the dock instead of an app. Its key says so: the disk is not asked while the dock is drawn.
// A group (shell/AppGroups) has its id for a target. A divider is a thin line between two pins; its target is a number.
enum class Place { None, Folder, File, Group, Divider };
Place PlaceOf(const Pin& pin);
Pin PlacePin(const std::wstring& path, Place kind);

// The C# app's data folder: %LOCALAPPDATA%\OneTaskBar\Data. Read only; the native app never writes there yet.
std::wstring LegacyDataFolder();
// The visible dock pins, in the order the C# dock shows them: the C# app's resolved list (startup-dock-cache.json:
// Windows taskbar pins, Explorer's order and dock-pins.json applied), falling back to dock-pins.json alone.
std::vector<Pin> LoadDockPins();
// The saved dock order (layout.json "dock.apps"): a key's rank, or INT_MAX when it has none. Keys compare
// case-insensitively, as in the C# LayoutStore.
int DockRank(const std::wstring& key);
// Reads layout.json again (after the order was changed).
void ReloadDockOrder();

}  // namespace otb
