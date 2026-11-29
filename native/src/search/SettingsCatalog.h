#pragma once
#include <functional>
#include <string>
#include <vector>

namespace otb {

// The settings the C# launcher search offers (LauncherSearch.Settings + WindowsSettingCatalog): a name, search words,
// a glyph and either an ms-settings page or a system program with fixed arguments. Typed words never become program
// names or arguments.
struct SearchSetting {
    std::wstring name, keywords, icon, uri, executable, arguments;
    // "One TaskBar 설정": the app's own settings window.
    bool AppSettings() const { return uri.empty() && executable.empty(); }
    void Open() const;
};

const std::vector<SearchSetting>& SearchSettings();
// The settings window, set by the owner of the panels.
extern std::function<void()> openAppSettings;

}  // namespace otb
