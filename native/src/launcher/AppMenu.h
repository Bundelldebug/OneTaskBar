#pragma once
#include <windows.h>

#include <functional>
#include <vector>

#include "shell/StartData.h"
#include "ui/GlassMenu.h"

namespace otb {

// WindowPicker.Menu(app, allowAdmin: true) for the Start and all-apps tiles: 새로 열기, 관리자 권한으로 실행 (not for
// packaged apps), the Start and dock pins (only while the C# app is not running: shell/DataStore), 작업 관리자 열기,
// and 창 닫기 while the app has windows; then `extra` after a separator. Runs the glass menu at the pointer, does what
// it offers itself, and returns the id of a chosen `extra` entry (ids from 100), else 0. `changed` is set when a pin
// changed.
// Resolves a concrete filesystem target (.exe/.lnk/etc.) suitable for ShellExecuteExW("runas"), including
// KnownFolder GUID AppIDs, direct paths, PATH executables, AppsFolder link targets, MSIX desktop-bridge
// manifests / AppExecutionAliases, and an optional live window fallback.
std::wstring ResolveElevationTarget(const std::wstring& appId, const std::wstring& target, const std::wstring& executable, HWND window = nullptr);
// Launches an application elevated ("runas") on a COM-initialized worker thread, resolving .lnk arguments and
// working directory when applicable. Returns true when an elevation target was resolved and dispatched.
bool LaunchElevated(const std::wstring& appId, const std::wstring& target, const std::wstring& executable, HWND window = nullptr);
int RunAppMenu(const StartTile& tile, const std::vector<GlassMenuItem>& extra, bool* changed = nullptr);
// Called after a dock pin changed from these menus (main.cpp reloads the dock).
extern std::function<void()> dockPinsChanged;

}  // namespace otb
