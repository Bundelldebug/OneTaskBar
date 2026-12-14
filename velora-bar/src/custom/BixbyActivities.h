#pragma once
#include "activity/Activities.h"
#include "core/Json.h"

namespace otb::custom {
// Samsung's Bixby for Windows (package SAMSUNGELECTRONICSCO.LTD.Bixby, UWPBixbyClient.exe): a live activity while its window
// is open or while it holds the microphone (listening). `listening` is what the microphone list says; the windows are
// looked at here, at most every 2 s. Empty while the LiveBixby setting is off or Bixby shows nothing.
std::vector<activity::Item> BixbyItems(const Json& settings, bool listening);
// The id Bixby is started with (its app list entry).
const wchar_t* BixbyAppId();
bool IsBixbyWindow(const std::wstring& appId, const std::wstring& executable);
}  // namespace otb::custom
