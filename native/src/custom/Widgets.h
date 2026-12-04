#pragma once
// widget colour mode, outline, battery ring thickness and device icons by name.
#include <string>

#include "core/Json.h"

namespace otb::custom {
struct WidgetPrefs {
    int theme = 0;          // WidgetTheme: 0 follows Windows, 1 light, 2 dark
    bool outline = false;   // WidgetOutline
    int ring = 5;           // WidgetRingThickness 2..8
};
inline WidgetPrefs widgets;
void ReloadWidgets(const Json& settings);
// DeviceIcons.Refine: a specific icon Windows gave stays; generic ones (and earbuds) come from the device name.
const char* RefineDeviceIcon(const char* icon, const std::wstring& name);
}  // namespace otb::custom
