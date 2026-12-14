#pragma once
// outlines, click-to-preview, rounded maximized windows, File Explorer / Whale dock menus.
#include <windows.h>

#include <string>
#include <vector>

#include "core/Json.h"

namespace otb::custom {
struct LookPrefs {
    bool dockOutline = false;     // DockOutline: a thin rim around the start, apps and status pieces
    bool panelOutline = false;    // PanelOutline: a thin rim on panel cards
    bool clickPreview = true;     // ClickShowsPreview: an app with several windows opens its previews on a click
    bool roundMaximized = true;   // RoundMaximizedWindows
};
inline LookPrefs look;
void ReloadLook(const Json& settings);

// Windows' own rounded corners for the foreground maximized window (not fullscreen ones), released when it no longer
// qualifies. Started once on the UI thread.
void StartWindowCorners();
void RestoreWindowCorners();

// File Explorer's taskbar menu folders: pinned Quick Access folders, then frequent ones (at most 10).
struct Place {
    std::wstring name, path;
};
void ExplorerPlaces(std::vector<Place>& pinned, std::vector<Place>& frequent);
bool IsExplorer(const std::wstring& appId, const std::wstring& executable);
// A pin that starts File Explorer however it was made (app id, explorer.exe target, shell: folder, its name).
template <class PinType>
bool IsExplorerPin(const PinType& pin) {
    if (IsExplorer(pin.appId, pin.executable) || IsExplorer(L"", pin.target)) return true;
    std::wstring name = pin.name;
    return name == L"파일 탐색기" || name == L"File Explorer" || name == L"Explorer" || name == L"탐색기";
}
bool IsWhale(const std::wstring& name, const std::wstring& executable);
}  // namespace otb::custom
