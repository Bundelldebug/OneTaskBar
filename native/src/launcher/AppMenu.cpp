#include "launcher/AppMenu.h"
#include "launcher/AppUninstall.h"
#include "ui/TouchInput.h"
#include "shell/AdminSupport.h"

#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <thread>

#include "core/Com.h"
#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb {

std::function<void()> dockPinsChanged;

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }

bool FileExists(const std::wstring& path) {
    if (path.empty() || path.find(L'!') != std::wstring::npos) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ResolveKnownFolderId(const std::wstring& id) {
    if (id.size() < 40 || id[0] != L'{') return {};
    size_t close = id.find(L'}');
    if (close == std::wstring::npos || close + 1 >= id.size() || id[close + 1] != L'\\') return {};
    GUID folderId{};
    if (FAILED(CLSIDFromString(id.substr(0, close + 1).c_str(), &folderId))) return {};
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, 0, nullptr, &base)) || !base) return {};
    std::wstring resolved = std::wstring(base) + id.substr(close + 1);
    CoTaskMemFree(base);
    return FileExists(resolved) ? resolved : L"";
}

std::wstring ResolveAppsFolderTarget(const std::wstring& appId) {
    if (appId.empty() || appId.find(L'!') != std::wstring::npos) return {};
    Com<IShellItem2> item;
    const std::wstring parsing = L"shell:AppsFolder\\" + appId;
    if (FAILED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, __uuidof(IShellItem2), item.PutVoid())) || !item) return {};
    PWSTR target = nullptr;
    std::wstring resolved;
    if (SUCCEEDED(item->GetString(PKEY_Link_TargetParsingPath, &target)) && target) {
        resolved = target;
        CoTaskMemFree(target);
    }
    return FileExists(resolved) ? resolved : L"";
}

}  // namespace

std::wstring ResolveElevationTarget(const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
    if (FileExists(target)) return target;
    if (FileExists(executable)) return executable;
    if (FileExists(appId)) return appId;
    if (auto known = ResolveKnownFolderId(appId); !known.empty()) return known;
    if (Same(appId, L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App") ||
        Same(appId, L"Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe!App")) {
        PWSTR localApp = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
            std::wstring wt = std::wstring(localApp) + L"\\Microsoft\\WindowsApps\\wt.exe";
            CoTaskMemFree(localApp);
            if (FileExists(wt)) return wt;
        }
    }
    if (auto linked = ResolveAppsFolderTarget(appId); !linked.empty()) return linked;
    return {};
}

static int ExecuteAppMenuChoice(auto& tile, bool*& changed, auto& ref, bool& onStart, bool& onDock, auto& windows,
    std::wstring& program, const std::wstring& elevated, bool& elevatable, int& choice) {
    switch (choice) {
    case 1:
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", program);
        return 0;
    case 2:
        if (elevatable) {
            std::thread([elevated] { ShellExecuteW(nullptr, L"runas", elevated.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
        }
        return 0;
    case 3:
        if (data::SetStartPinned(ref, !onStart) && changed) *changed = true;
        return 0;
    case 4:
        if (data::SetDockPinned(ref, !onDock)) {
            if (changed) *changed = true;
            if (dockPinsChanged) dockPinsChanged();
        }
        return 0;
    case 5:
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
    case 6:
        for (HWND window : windows)
            if (IsWindow(window)) admin::Close(window);
        return 0;
    case 7:
        UninstallApp(tile.name, tile.appId, tile.target, tile.executable);
        return 0;
    default:
        return choice >= 100 ? choice : 0;
    }
}

int RunAppMenu(const StartTile& tile, const std::vector<GlassMenuItem>& extra, bool* changed) {
    data::AppRef ref{tile.key, tile.name, tile.appId, tile.target, tile.executable};
    bool writable = data::Writable(), onStart = data::StartPinned(ref), onDock = false;
    for (const auto& pin : LoadDockPins())
        if (Same(pin.key, tile.key) || Same(pin.Identity(), tile.Identity())) onDock = true;
    std::vector<HWND> windows;
    for (const auto& window : ListAppWindows())
        if (Same(window.appId, tile.appId) || Same(window.executable, tile.executable)) windows.push_back(window.handle);
    std::wstring program = !tile.target.empty() ? tile.target : tile.executable;
    std::wstring elevated = ResolveElevationTarget(tile.appId, tile.target, tile.executable);
    bool elevatable = !elevated.empty();
    std::vector<GlassMenuItem> entries = {{1, L"새로 열기", "window"},
                                          {2, L"관리자 권한으로 실행", "shield", elevatable},
                                          {3, onStart ? L"시작 화면에서 고정 해제" : L"시작 화면에 고정", "pin", writable},
                                          {4, onDock ? L"독에서 고정 해제" : L"독에 고정", "pin", writable},
                                          {5, L"작업 관리자 열기", "window"}};
    if (!windows.empty()) entries.push_back({6, L"창 닫기", "close"});
    entries.push_back({7, L"앱 삭제", "close", CanUninstall(tile.appId, tile.target, tile.executable)});
    if (!extra.empty()) {
        entries.push_back({});
        entries.insert(entries.end(), extra.begin(), extra.end());
    }
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run(entries, at);
    return ExecuteAppMenuChoice(tile, changed, ref, onStart, onDock, windows, program, elevated, elevatable, choice);
}

}  // namespace otb
