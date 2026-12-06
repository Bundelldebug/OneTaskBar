#pragma once
#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::activity {
// Ordinary device notices are short lived events, never fabricated ongoing tasks.
bool DeviceNotice(const NotificationFeed::Item& notice, Kind& kind, const char*& setting);
bool SamsungSource(const std::wstring& appId, const std::wstring& executable, Kind& kind, const char*& setting);
}
