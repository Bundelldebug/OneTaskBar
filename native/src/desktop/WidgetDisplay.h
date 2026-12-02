#pragma once
#include "core/Json.h"
#include "desktop/WidgetScreens.h"

namespace otb::widgets {

struct DisplayStyle {
    bool enabled = true, glass = true;
    int opacity = 100, blur = 0;
};

// Missing profile fields inherit the existing global settings. Explicit monitor identities never migrate
// to another connected display merely because their own monitor was unplugged.
DisplayStyle ReadDisplayStyle(const Json& settings, const std::wstring& identity, const std::wstring& device = L"");
void SetDisplayStyle(Json& settings, const std::wstring& identity, const char* field, Json value);
void KeepOtherDisplays(std::vector<Json>& slots, const std::vector<WidgetScreen>& screens, int target);

}  // namespace otb::widgets
