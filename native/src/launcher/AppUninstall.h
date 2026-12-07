#pragma once
#include <string>

namespace otb {

// "앱 삭제" for the app menus (Start, all apps, search, dock): asks first, then removes a packaged app through
// Remove-AppxPackage or runs a desktop app's own uninstaller from the Windows uninstall list; when neither is found
// (or the removal fails) the Windows Installed apps page opens. Returns at once: the question and the work run on a
// worker thread.
void UninstallApp(const std::wstring& name, const std::wstring& appId, const std::wstring& target, const std::wstring& executable);

// True when there is something to remove: a packaged id or a desktop program (not an empty entry).
bool CanUninstall(const std::wstring& appId, const std::wstring& target, const std::wstring& executable);

}  // namespace otb
