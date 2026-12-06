#pragma once
#include <uiautomation.h>
#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::custom {
struct SamsungSignal {
    std::wstring text;
    double progress = -1;
};
struct SamsungStatus {
    bool active = false;
    std::wstring detail;
    double progress = -1;
};
SamsungStatus SamsungOperation(activity::Kind kind, const std::vector<SamsungSignal>& signals);
std::vector<activity::Item> SamsungItems(IUIAutomation* automation, const Json& settings);
}
