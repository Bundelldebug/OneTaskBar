#include "desktop/WidgetDisplay.h"

#include <algorithm>

namespace otb::widgets {

DisplayStyle ReadDisplayStyle(const Json& settings, const std::wstring& identity, const std::wstring& device) {
    DisplayStyle style;
    style.glass = settings["WidgetGlass"].Bool(true);
    style.opacity = std::clamp(int(settings["WidgetOpacity"].Number(100)), 10, 100);
    style.blur = std::clamp(int(settings["WidgetBlur"].Number(0)), 0, 40);
    const Json* profile = nullptr;
    for (const auto& row : settings["NativeWidgetDisplays"].Items()) {
        const std::wstring saved = row["Monitor"].String();
        if (_wcsicmp(saved.c_str(), identity.c_str()) == 0) {
            profile = &row;
            break;
        }
        if (!device.empty() && _wcsicmp(saved.c_str(), device.c_str()) == 0) {
            profile = &row;
        }
    }
    if (profile) {
        style.enabled = (*profile)["Enabled"].Bool(true);
        style.glass = (*profile)["Glass"].Bool(style.glass);
        style.opacity = std::clamp(int((*profile)["Opacity"].Number(style.opacity)), 10, 100);
        style.blur = std::clamp(int((*profile)["Blur"].Number(style.blur)), 0, 40);
    }
    return style;
}

void SetDisplayStyle(Json& settings, const std::wstring& identity, const char* field, Json value) {
    Json profiles = settings["NativeWidgetDisplays"];
    if (profiles.Type() != Json::Kind::Array) {
        profiles = Json::Array();
    }
    for (auto& row : profiles.MutableItems()) {
        if (_wcsicmp(row["Monitor"].String().c_str(), identity.c_str()) != 0) {
            continue;
        }
        row.Set(field, std::move(value));
        settings.Set("NativeWidgetDisplays", std::move(profiles));
        return;
    }
    Json row = Json::Object();
    row.Set("Monitor", Json::Of(identity));
    row.Set(field, std::move(value));
    profiles.Push(std::move(row));
    settings.Set("NativeWidgetDisplays", std::move(profiles));
}

void KeepOtherDisplays(std::vector<Json>& slots, const std::vector<WidgetScreen>& screens, int target) {
    slots.erase(std::remove_if(slots.begin(), slots.end(), [&](const Json& row) {
        return FindWidgetScreen(screens, row["Monitor"].String()) == target;
    }), slots.end());
}

}  // namespace otb::widgets
