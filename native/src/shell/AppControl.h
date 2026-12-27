#pragma once
#include <optional>
#include <windows.h>

#include <functional>
#include <memory>

#include "shell/StartKey.h"

namespace otb {

// The app's hidden top-level window: `--stop` closes it, a sign-out or shutdown reaches it, and with `replace` it
// keeps Explorer's taskbar away (shell/Takeover) and listens for the Windows key (shell/StartKey).
class AppControl {
public:
    static constexpr wchar_t kClass[] = L"OneTaskBar.Native.Control";
    // `replace` takes Explorer's taskbar until this object goes.
    explicit AppControl(bool replace);
    ~AppControl();
    AppControl(const AppControl&) = delete;
    AppControl& operator=(const AppControl&) = delete;

    // Windows key alone (false) or Win+S (true).
    std::function<void(bool search)> startKey;
    // Alt+Tab: a StartKey::Command from kSwitchCycle on, with its value.
    std::function<void(int command, int value)> switchKey;
    // Win+number: the app at that place of the dock, or one more window of it.
    std::function<void(int index, bool another)> dockKey;
    std::function<void(bool status)> dockFocus;  // Win+T, Win+B
    // Win+Tab.
    std::function<void()> taskViewKey;
    // The pointer rests in a corner that does something.
    std::function<void(int action)> cornerRest;
    // The wallpaper, display or work area changed.
    std::function<void(bool)> desktopChanged;
    std::function<void()> maintainWidgets;
    // The Windows taskbar was shown or hidden again (ShowTray).
    std::function<void(bool shown)> trayShown;
    // `--settings` from another start of the app.
    std::function<void()> openSettings;
    static constexpr UINT kSettingsMessage = WM_APP + 92;
    // --open-panel widgets (the desktop's right-click entry).
    std::function<void()> addWidgets;
    static constexpr UINT kWidgetsMessage = WM_APP + 93;
    // Read-only runtime state bits (no titles, app names, notifications or user data).
    std::function<UINT32()> runtimeState;
    static constexpr UINT kRuntimeStateMessage = WM_APP + 95;
    // maintenance::BeginLinkNotifications' answer (an outside::Result).
    std::function<void(int result)> notificationsLinked;
    static constexpr UINT kLinkedMessage = WM_APP + 96;
    // Shows the Windows taskbar, with its tray icons, until the pointer and the keyboard have left it for a while.
    void ShowTray();

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    LRESULT Message(UINT message, WPARAM w, LPARAM l);
    LRESULT Resumed(WPARAM event);
    void EndTray();

    HWND window = nullptr;
    int keepTicks = 0;
    bool replace = false, tray = false;
    ULONGLONG trayUsed = 0;
    UINT taskbarCreated = 0;
    bool refreshDesktop = false;
    std::unique_ptr<StartKey> keys;

    void TrackTrayUsage();
    std::optional<LRESULT> DispatchShellControl(UINT& message, WPARAM& wParam, LPARAM& lParam);
};

}  // namespace otb
