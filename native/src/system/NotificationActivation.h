#pragma once
#include <windows.h>

#include <string>

#include "system/NotificationFeed.h"

namespace otb::activation {

// C# NotificationActivation.Open: the notification's own action, as pressing it in Windows would run it. Its toast is
// read from Windows' notification database (or the sender's history): a protocol link is opened, or its arguments go
// to the app's toast activator. An app with neither gets the entry pressed in the Windows notification centre; the
// app is only started when that cannot be opened. Runs on its own thread.
void Open(const NotificationFeed::Item& item);

// Like Open, but the toast's own button comes first (a toast whose body only starts the app and whose button does the
// work, as Samsung Internet's tab hand-over); without a button it behaves as Open.
void OpenAction(const NotificationFeed::Item& item);

// The toast XML Windows keeps for this notification of that sender (its database, read only); empty when there is none.
std::wstring StoredXml(const std::wstring& appId, UINT32 id);
}  // namespace otb::activation
