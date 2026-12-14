#pragma once
#include <functional>
#include <string>
#include <vector>

#include <windows.h>

#include "core/Json.h"

namespace otb {

// What the settings window shows: the C# WelcomeWindow's sections, each a column of blocks (one per child of the C#
// StackPanel, so the separators fall where the C# window puts them).
namespace settings {

enum class Kind {
    Heading,       // SubHeading: the small accent title that starts a group
    Note,          // a wrapped text (`text` when it changes)
    Toggle,        // Row: title, description and a switch
    Choice,        // ChoiceRow: two chips at the right
    Chips,         // a title and chips: `columns` equal ones, or wrapped when 0
    Glow,          // the Fluid glow chips with their colour dots
    Buttons,       // action chips in a row (wrapping), or one across the page
    Slider,        // MaterialSlider and the dock size sliders
    Combo,         // a drop-down list with an optional title above and note below
    DesktopStyle,  // the four desktop style cards
    Expander,      // a header that shows `children`
    Input,         // a text box with a button
    Power,         // the desktop PC watts number box
    Info,          // a label and a value (software information)
    Charge,        // the battery preview and its button
    Wallpaper,     // the wallpaper preset pair
};

struct Block {
    Kind kind;
    std::wstring title, detail;
    std::vector<std::wstring> options;
    std::function<int()> get;
    std::function<void(int)> set;
    std::function<std::wstring()> text;
    std::function<void(const std::wstring&)> submit;  // Input
    std::function<bool()> visible, enabled;
    bool faded = true;  // a disabled block is drawn faded (C# leaves some, like the material tuning, looking alike)
    std::vector<Block> children;
    int low = 0, high = 100, step = 1, columns = 0;
    const wchar_t* unit = L"";
    const char* symbol = "desktops";
    float left = 15, top = 8, right = 15, bottom = 8;  // Buttons, Note: the C# Margin
    bool stretch = false, masked = false, bold = false;
    bool compact = false;  // Combo: a short selection trailing the label and supporting text
    bool chip = false;                       // Expander: a chip (detail is its open label) rather than a header row
    std::vector<std::wstring> extra;         // Chips: action chips under the choices
    std::function<void(int)> extraSet;
    float size = 13;  // Note
    bool muted = true;
    int field = -1;  // Input, Power: the window's text box
    // The native app does not act on it yet: shown on the "미구현 기능" page instead of its own. Dropping the mark when
    // the feature arrives puts it back where C# has it.
    bool missing = false;
};

struct Section {
    std::wstring name;
    const char* icon;
    std::vector<Block> blocks;
    std::function<bool()> visible;  // the Fluid page only with the Fluid UI
    std::wstring summary, keywords;
    int parent = -1;
    std::vector<int> destinations;
    std::vector<std::wstring> summaryParts;
    bool versionPicker = false;
};

// settings.json as the window shows it: read on opening and after every change.
class Prefs {
public:
    void Load();
    bool Flag(const char* key, bool fallback) const;
    int Int(const char* key, int fallback) const;
    std::wstring Text(const char* key, const std::wstring& fallback = L"") const;
    std::vector<std::wstring> List(const char* key) const;
    bool Has(const char* key) const { return data.Has(key); }
    const Json& Snapshot() const { return data; }
    // Writes through data::EditPreferences and reads the file again; false (with nothing changed) when refused.
    bool Edit(const std::function<void(Json&)>& change);

private:
    Json data;
};

// What a page asks of the running app.
struct Host {
    // A setting was written (its name in settings.json): apply it.
    std::function<void(const std::string& key)> changed;
    // An app action ("replace", "autohide", "startup", "quit", ...) with its argument; returns a status line or empty.
    std::function<std::wstring(const std::string& name, int value)> action;
    // The state of an app switch that is not in settings.json ("replace", "autohide", "startup").
    std::function<bool(const std::string& name)> state;
    // "날씨 위치" 적용: looks the place up and stores it; calls `done` with the line to show.
    std::function<void(const std::wstring& place, std::function<void(const std::wstring&)> done)> place;
    // "업데이트 확인": asks GitHub on a worker; calls `done` with the line to show.
    std::function<void(bool betas, std::function<void(const std::wstring&)> done)> update;
    std::function<void(std::function<void(const std::wstring&, bool done)> report)> install;
};

struct Context {
    Prefs* prefs;
    Host* host;
    std::function<void(const std::wstring&)> status;  // the line under the header
    std::function<void()> refresh;                    // read again and redraw
    std::function<HWND()> window;                     // owner of file and colour dialogs
    // Optional dialog adapters for isolated fixtures. Production uses the standard Windows dialogs.
    std::function<std::wstring(const wchar_t*, const wchar_t*)> pickFile;
    std::function<std::wstring(const std::wstring&)> pickColor;
};

std::vector<Section> BuildSections(const Context& context);

}  // namespace settings

}  // namespace otb
