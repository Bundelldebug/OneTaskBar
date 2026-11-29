#pragma once
#include <functional>
#include <string>
#include <vector>

#include "gfx/Surface.h"

namespace otb {

// The C# settings window (WelcomeWindow with SettingsPages): "설정", the category list on the left and the chosen
// page on the right. Only the settings the native app acts on are listed; they are written to the C# settings.json.
class SettingsWindow {
public:
    SettingsWindow();
    void Open();
    // A setting was changed and saved (its name in settings.json).
    std::function<void(const std::string& key)> changed;

private:
    // Version: the C# UI version picker (UIVersionPicker), three segments writing UIVersion.
    // Stepper: the dock size (DockSizing, 60 to 140 % in steps of 5).
    enum class Kind { Toggle, Choice, Note, Version, Stepper, Segment, Item };
    struct Row {
        Kind kind;
        const char* key;
        std::wstring title, description;
        bool fallback;
        const wchar_t* off;  // Choice: the labels for false and true
        const wchar_t* on;
        bool value = false;
        int number = 85;  // Version, Stepper, Segment (the chosen option)
        std::vector<std::wstring> options;  // Segment
        const wchar_t* item = nullptr;      // Item: the DockStatusItems key
    };
    struct Section {
        std::wstring name;
        const char* icon;
        UINT32 color;
        std::vector<Row> rows;
    };
    struct Spot {
        D2D1_RECT_F rect;
        int id;
    };

    void Load();
    void Place();
    void Render();
    void Page(ID2D1DeviceContext* context, const D2D1_RECT_F& area);
    void Click(int id);
    int HitTest(float x, float y) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);

    Surface surface;
    std::vector<Section> sections;
    std::vector<Spot> spots;
    std::wstring status;
    int page = 0, hover = -1, down = -1;
    bool tracking = false;
    float width = 1000, height = 740, scroll = 0, extent = 0;
};

}  // namespace otb
