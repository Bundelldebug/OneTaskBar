#pragma once
#include <string>
#include <vector>

namespace otb {

// The quick settings toggles and shortcuts that need no device watcher of their own (C# QuickActionCatalog,
// QuickSettingCatalog and ShellController.InvokeQuickAction): their titles and icons, the app's own switches kept in
// settings.json, the theme, keep-awake, automatic start and the Samsung apps. Mute, power saving, Wi-Fi, Bluetooth and
// do-not-disturb stay with the panel that watches them.
namespace toggles {

struct Spec {
    const wchar_t* key;
    const char* icon;
    const wchar_t* title;
    const char* preference;  // the PreferenceData member of a settings switch, else nullptr
    bool standard;           // that member's default
};

const Spec* Find(const std::wstring& key);
// Every key in QuickToggleOrder.Defaults order.
const std::vector<std::wstring>& Order();
// QuickActionCatalog.DefaultOutside: not in the toggle group until put there.
bool DefaultOutside(const std::wstring& key);
// Re-reads settings.json, the installed Samsung apps, the theme and the startup entry.
void Reload();
// Whether this module answers for `key` (On / Invoke).
bool Handles(const std::wstring& key);
bool On(const std::wstring& key);
bool Available(const std::wstring& key);
// The line under the title of a wide tile.
std::wstring Caption(const std::wstring& key);
// Runs it. Returns the settings.json key it changed (empty when none), for the owner to apply.
std::string Invoke(const std::wstring& key);
// QuickSliderScroll: the wheel over a slider changes its value.
bool SliderScroll();
// The AppsFolder id of the app a shortcut starts ("buds", "devices", the Samsung features, "samsung-settings").
std::wstring AppFor(const std::wstring& key);

}  // namespace toggles

}  // namespace otb
