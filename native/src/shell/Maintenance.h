#pragma once
#include <windows.h>

#include "shell/OutsideRun.h"

// Two things the installed app can ask for after setup: (re)connecting Windows notifications, and removing an earlier
// C# installation. Each runs a payload script from the app's folder in a plain copy outside the package
// (outside::Run), so registry and file changes are the real ones.
namespace otb::maintenance {

// The installed copy with the registration script beside it. Other copies cannot take the app's identity.
bool CanLinkNotifications();
// The C# app (or what its uninstaller left registered) is still beside the installed native app.
bool ClassicPresent();

// App side. Asks Windows for the elevated registration on a worker and posts `message` to `target` with the
// outside::Result in wParam. False when one is already running.
bool BeginLinkNotifications(HWND target, UINT message);

// In the plain copy: --link-notifications and --remove-classic.
outside::Result RunLinkNotifications();
outside::Result RunRemoveClassic();

}  // namespace otb::maintenance
