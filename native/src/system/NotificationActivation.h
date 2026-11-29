#pragma once
#include <string>

namespace otb::activation {

// C# NotificationActivation.Open: the notification's own action, as pressing it in Windows would run it. The toast is
// found in the sending app's history by its words; its protocol link is opened, or its arguments go to the app's toast
// activator. Without either, the app itself is started. Runs on its own thread.
void Open(const std::wstring& appId, const std::wstring& title, const std::wstring& body);

}  // namespace otb::activation
