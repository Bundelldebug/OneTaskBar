#pragma once
#include <windows.h>

#include <string>

namespace otb {

// C# NativeNotificationRoute.History: for a notification whose app takes no activation call of its own, the Windows
// notification centre is opened transparent, the matching entry is pressed there, and the centre is closed again. So
// the app receives exactly what pressing it in Windows would send.
namespace notification_center {

struct Entry {
    std::wstring app, title, body;
    INT64 created = 0;  // FILETIME (UTC)
};

// True when the centre was reached (the entry pressed, or the centre left open for the user to choose); false when it
// could not be opened. Blocks for up to about a second: worker threads only, with COM initialised.
// press false only looks the entry up (the --center-test check).
bool Open(const Entry& entry, bool press = true);

// Makes a centre left transparent by a killed process visible again.
void Recover();

}  // namespace notification_center

}  // namespace otb
