#include "shell/AppControl.h"
#include "gfx/FrameClock.h"

#include "shell/AdminSupport.h"
#include "core/RustFeatures.h"
#include "shell/AdminTrust.h"
#include "shell/Recovery.h"
#include "shell/Takeover.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr UINT kKeyMessage = WM_APP + 91;
constexpr UINT_PTR kKeepTimer = 1, kTrayTimer = 2, kDesktopTimer = 3;
}  // namespace

AppControl::AppControl(bool replace) : replace(replace) {
    WNDCLASSW type{};
    type.lpfnWndProc = &AppControl::Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    RegisterClassW(&type);
    // A hidden top-level window (not message-only), so broadcasts such as TaskbarCreated reach it.
    window = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"One TaskBar · control", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, this);
    if (window) recovery::ArmFault(window);
    // The administrator helper's keys come down to this window.
    if (window) ChangeWindowMessageFilterEx(window, admin::kRemoteKey, MSGFLT_ALLOW, nullptr);
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        admin::EnsureRunning();
    if (!replace || !window) return;
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    takeover::StartGuard();
    takeover::Take();
    takeover::StartKeeping();
    SetTimer(window, kKeepTimer, 1500, nullptr);
    keys.reset(new StartKey(window, kKeyMessage));
}

AppControl::~AppControl() {
    // The helper leaves with the app, so an update can replace the files.
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        admin::Quit();
    keys.reset();
    if (replace) takeover::Restore();
    if (window) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        DestroyWindow(window);
    }
}

void AppControl::ShowTray() {
    if (!replace) return;
    if (tray) {
        EndTray();
        return;
    }
    tray = true;
    trayUsed = GetTickCount64() + 4000;  // time to reach it
    takeover::Reveal(true);
    if (trayShown) trayShown(true);
    SetTimer(window, kTrayTimer, 400, nullptr);
}

void AppControl::EndTray() {
    if (!tray) return;
    tray = false;
    KillTimer(window, kTrayTimer);
    takeover::Reveal(false);
    if (trayShown) trayShown(false);
}

void AppControl::TrackTrayUsage() {
    ULONGLONG now = GetTickCount64();
    if (takeover::InUse()) {
        if (now > trayUsed) trayUsed = now;
    } else if (now > trayUsed + 2500) {
        EndTray();
    }
}

std::optional<LRESULT> AppControl::DispatchShellControl(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case kKeyMessage:
        if (wParam == StartKey::kTaskView) {
            if (taskViewKey) taskViewKey();
        } else if (wParam == StartKey::kDockApp) {
            if (dockKey) dockKey(int(lParam & 0xFF), (lParam & 0x100) != 0);
        } else if (wParam == StartKey::kDockFocus) {
            if (dockFocus) dockFocus(lParam != 0);
        } else if (wParam == StartKey::kCorner) {
            if (cornerRest) cornerRest(int(lParam));
        } else if (wParam == StartKey::kFindMouse) {
            if (!StartKey::OverFullscreen()) otb_find_mouse(style::Animations());
        } else if (wParam == StartKey::kLockKey) {
            otb_lock_key(int(lParam), rust::Lang());
        } else if (wParam >= StartKey::kSwitchCycle) {
            if (switchKey) switchKey(int(wParam), int(lParam));
        } else if (startKey) {
            startKey(wParam == StartKey::kSearch);
        }
        return 0;
    case WM_TIMER:
        if (wParam == kKeepTimer) {
            if (maintainWidgets) maintainWidgets();
            if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
                admin::EnsureRunning();
            // Not in the first seconds, and never over a game.
            if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) && ++keepTicks >= 6 && !StartKey::OverFullscreen()) admin::OfferUpdate();
        } else if (wParam == kDesktopTimer) {
            KillTimer(window, kDesktopTimer);
            const bool force = refreshDesktop;
            refreshDesktop = false;
            if (desktopChanged) desktopChanged(force);
        } else if (wParam == kTrayTimer) {
            TrackTrayUsage();
        } else if (wParam == recovery::kFaultTimer) {
            KillTimer(window, recovery::kFaultTimer);
            recovery::RaiseFault();
        }
        return 0;
    case admin::trust::kConfirm:
        return admin::trust::Answer(UINT(wParam), reinterpret_cast<HWND>(lParam));
    case admin::kRemoteKey:
        return StartKey::Remote(DWORD(wParam), int(lParam));
    case kWidgetsMessage:
        if (addWidgets) addWidgets();
        return 0;
    case kLinkedMessage:
        if (notificationsLinked) notificationsLinked(int(wParam));
        return 0;
    }
    return std::nullopt;
}

// Windows woke up: the desktop is built again a moment later.
LRESULT AppControl::Resumed(WPARAM event) {
    if (event == PBT_APMRESUMEAUTOMATIC || event == PBT_APMRESUMESUSPEND) {
        refreshDesktop = true;
        SetTimer(window, kDesktopTimer, 800, nullptr);
        if (!style::Animations()) style::Reload();
    }
    return TRUE;
}

LRESULT AppControl::Message(UINT message, WPARAM w, LPARAM l) {
    if (taskbarCreated && message == taskbarCreated) {
        takeover::Maintain();
        refreshDesktop = true;
        SetTimer(window, kDesktopTimer, 800, nullptr);
        return 0;
    }
    if (auto handled = DispatchShellControl(message, w, l)) return *handled;
    switch (message) {
    case kRuntimeStateMessage:
        if (w == 2) return 0x4F544246;  // diagnostic counter availability
        if (w == 1) return FrameClock::Instance().Frames();
        return runtimeState ? runtimeState() : 0;
    case kSettingsMessage:
        if (openSettings) openSettings();
        return 0;
    case WM_POWERBROADCAST:
        return Resumed(w);
    case WM_SETTINGCHANGE:
        if (w == SPI_SETCLIENTAREAANIMATION || w == SPI_SETHIGHCONTRAST) style::Reload();
        if (w == SPI_SETHIGHCONTRAST) refreshDesktop = true;
        [[fallthrough]];
    case WM_DISPLAYCHANGE:
        // Several arrive together: one rebuild a moment after the last.
        if (message == WM_DISPLAYCHANGE || w == SPI_SETDESKWALLPAPER)
            refreshDesktop = true;
        if (refreshDesktop || w == SPI_SETWORKAREA)
            SetTimer(window, kDesktopTimer, 800, nullptr);
        return 0;
    case WM_CLOSE:
        PostQuitMessage(0);
        return 0;
    case WM_ENDSESSION:
        if (w && replace) takeover::Restore();
        return 0;
    default:
        return DefWindowProcW(window, message, w, l);
    }
}

LRESULT CALLBACK AppControl::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
        auto* self = static_cast<AppControl*>(create->lpCreateParams);
        self->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<AppControl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Message(message, w, l) : DefWindowProcW(window, message, w, l);
}

}  // namespace otb
