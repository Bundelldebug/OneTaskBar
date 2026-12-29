#pragma once
#include <windows.h>

#include "shell/OutsideRun.h"

// Things the installed app can ask for after setup: (re)connecting Windows notifications, removing an earlier C#
// installation, and installing a downloaded update. The first two run a payload script from the app's folder in a plain copy outside the package
// (outside::Run), so registry and file changes are the real ones.
namespace otb::maintenance {

// The installed copy with the registration script beside it. Other copies cannot take the app's identity.
bool CanLinkNotifications();
// This Windows accepts the registration: it is at least the version the registration's manifest asks for (Windows 11).
bool WindowsLinksNotifications();
// The C# app (or what its uninstaller left registered) is still beside the installed native app.
bool ClassicPresent();
// Only the installed copy updates itself; the portable one is pointed at the release page.
bool CanInstallUpdate();

// App side. Asks Windows for the elevated registration on a worker and posts `message` to `target` with the
// outside::Result in wParam. False when one is already running.
bool BeginLinkNotifications(HWND target, UINT message);

// In the plain copy: --link-notifications and --remove-classic.
outside::Result RunLinkNotifications();
outside::Result RunRemoveClassic();
// In the plain copy: --install-update <sha256>. Starts update::SetupFile() quietly when it still has that digest and
// does not wait: the setup program closes every copy of this program, this one too.
outside::Result RunInstallUpdate(const std::wstring& commandLine);

}  // namespace otb::maintenance
