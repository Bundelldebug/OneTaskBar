#include "launcher/AppMenu.h"
#include "ui/TouchInput.h"
#include "shell/AdminSupport.h"

#include <windows.h>
#include <shellapi.h>

#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb {

std::function<void()> dockPinsChanged;

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }

}  // namespace

int RunAppMenu(const StartTile& tile, const std::vector<GlassMenuItem>& extra, bool* changed) {
    data::AppRef ref{tile.key, tile.name, tile.appId, tile.target, tile.executable};
    bool writable = data::Writable(), onStart = data::StartPinned(ref), onDock = false;
    for (const auto& pin : LoadDockPins())
        if (Same(pin.key, tile.key) || Same(pin.Identity(), tile.Identity())) onDock = true;
    std::vector<HWND> windows;
    for (const auto& window : ListAppWindows())
        if (Same(window.appId, tile.appId) || Same(window.executable, tile.executable)) windows.push_back(window.handle);
    // AdminLaunch.Prepare: a program or shortcut; packaged apps (an AppUserModelID with "!") cannot be elevated.
    std::wstring program = !tile.target.empty() ? tile.target : tile.executable;
    bool elevatable = !program.empty() && tile.appId.find(L'!') == std::wstring::npos;
    std::vector<GlassMenuItem> entries = {{1, L"새로 열기", "window"},
                                          {2, L"관리자 권한으로 실행", "shield", elevatable},
                                          {3, onStart ? L"시작 화면에서 고정 해제" : L"시작 화면에 고정", "pin", writable},
                                          {4, onDock ? L"독에서 고정 해제" : L"독에 고정", "pin", writable},
                                          {5, L"작업 관리자 열기", "window"}};
    if (!windows.empty()) entries.push_back({6, L"창 닫기", "close"});
    if (!extra.empty()) {
        entries.push_back({});
        entries.insert(entries.end(), extra.begin(), extra.end());
    }
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run(entries, at);
    switch (choice) {
    case 1:
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", program);
        return 0;
    case 2:
        ShellExecuteW(nullptr, L"runas", program.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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
    default:
        return choice >= 100 ? choice : 0;
    }
}

}  // namespace otb
