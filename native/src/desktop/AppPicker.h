#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "search/SearchData.h"
#include "ui/TextField.h"

namespace otb {

// "다른 앱 고르기" for a desktop widget: a 400 x 560 panel glass sheet in the middle of the screen with a search box
// over the installed apps (Data\apps.json). A press picks the app and closes the sheet; Escape or a press elsewhere
// closes it without a change.
class AppPicker {
public:
    AppPicker();
    void Open();
    void Hide();
    // The picked app's AppUserModelID.
    std::function<void(const std::wstring& appId)> chosen;

private:
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Render();
    std::vector<const CatalogApp*> Shown() const;
    int At(float x, float y) const;

    Surface surface{L"One TaskBar · 앱 고르기", false, true};
    TextField search;
    std::vector<CatalogApp> apps;
    int hovered = -1;
    float scroll = 0;
    bool tracking = false;

    bool SelectPickerRow(float& x, float& y);
    bool TrackPickerRow(float& x, float& y);
};

}  // namespace otb
