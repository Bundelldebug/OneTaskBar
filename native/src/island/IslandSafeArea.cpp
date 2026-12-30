#include "island/Island.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <dwmapi.h>
#include "core/ThreadLocal.h"
#include "ui/Style.h"

namespace otb {
namespace {
ThreadLocal<std::vector<Island*>> safeWatchers;
}

float Island::SafeAreaHeight() const {
    return std::max(32.f, style::dockInset);
}

void Island::WatchSafeArea(bool on) {
    auto& safeWatching = safeWatchers.Get();
    if (!on) {
        for (auto hook : safeHooks) {
            UnhookWinEvent(hook);
        }
        safeHooks.clear();
        safeWatching.erase(std::remove(safeWatching.begin(), safeWatching.end(), this), safeWatching.end());
        safeQueued = false;
        if (safeWatching.empty() && safeBlack && safeAreaChanged) {
            safeAreaChanged(false);
        }
        return;
    }
    if (!holdsBand || !safeHooks.empty()) {
        return;
    }
    for (const auto& range : {std::pair{DWORD(EVENT_SYSTEM_FOREGROUND), DWORD(EVENT_SYSTEM_FOREGROUND)},
                              std::pair{DWORD(EVENT_SYSTEM_MOVESIZEEND), DWORD(EVENT_SYSTEM_MINIMIZEEND)},
                              std::pair{DWORD(EVENT_OBJECT_LOCATIONCHANGE), DWORD(EVENT_OBJECT_LOCATIONCHANGE)}}) {
        auto hook = SetWinEventHook(range.first, range.second, nullptr, SafeAreaEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (hook) {
            safeHooks.push_back(hook);
        }
    }
    if (!safeHooks.empty()) {
        safeWatching.push_back(this);
    }
}

void CALLBACK Island::SafeAreaEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!window || (event >= EVENT_OBJECT_CREATE && (object != OBJID_WINDOW || child))) {
        return;
    }
    for (auto island : safeWatchers.Get()) {
        if (island->safeQueued || std::find(island->safeHooks.begin(), island->safeHooks.end(), hook) == island->safeHooks.end()) {
            continue;
        }
        island->safeQueued = PostMessageW(island->Handle(), kSafeAreaMessage, 0, 0) != FALSE;
    }
}

void Island::RefreshSafeArea() {
    UpdateSafeArea(GetForegroundWindow());
}

void Island::UpdateCurtainBounds(const HMONITOR& monitor, MONITORINFO& info, const bool& black) {
    const bool changed = black != safeBlack;
    safeBlack = black;
    if (!black) {
        if (safeCurtain) {
            safeCurtain->Hide();
        }
        if (changed && safeAreaChanged) {
            safeAreaChanged(false);
        }
        return;
    }
    if (!safeCurtain) {
        safeCurtain = std::make_unique<Surface>(L"One TaskBar · Island safe area", true, true);
        safeCurtain->SetBackdropHidden(true);
    }
    safeCurtain->UseMonitorDpi(monitor);
    const float scale = safeCurtain->Scale();
    RECT bounds = info.rcMonitor;
    bounds.bottom = bounds.top + LONG(std::lround(SafeAreaHeight() * scale));
    if (!EqualRect(&bounds, &safeBounds)) {
        safeBounds = bounds;
        safeCurtain->Place(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
        safeCurtain->Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(colour::kBlack)); });
    }
    if (changed || !safeCurtain->Visible()) {
        safeCurtain->Show();
    }
    if (safeAreaChanged) {
        safeAreaChanged(true);
    }
    ShowWindow(Handle(), SW_SHOWNA);
    SetWindowPos(Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void Island::UpdateSafeArea(HWND front) {
    if (!holdsBand) {
        return;
    }
    const HMONITOR monitor = MonitorFromWindow(Handle(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) {
        return;
    }
    DWORD process = 0;
    GetWindowThreadProcessId(front, &process);
    if (front && process != GetCurrentProcessId() && MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST) == monitor) {
        wchar_t name[80]{};
        GetClassNameW(front, name, ARRAYSIZE(name));
        if (wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0) {
            safeTarget = nullptr;
        } else if (wcscmp(name, L"Shell_TrayWnd") != 0 && wcscmp(name, L"Shell_SecondaryTrayWnd") != 0) {
            safeTarget = front;
        }
    }
    RECT frame{};
    DWORD cloaked = 0;
    const bool eligible = safeTarget && IsWindow(safeTarget) && IsWindowVisible(safeTarget) && !IsIconic(safeTarget) &&
                          MonitorFromWindow(safeTarget, MONITOR_DEFAULTTONEAREST) == monitor && GetWindowRect(safeTarget, &frame);
    if (eligible) {
        DwmGetWindowAttribute(safeTarget, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    }
    const bool full = eligible && frame.left <= info.rcMonitor.left + 1 && frame.top <= info.rcMonitor.top + 1 &&
                      frame.right >= info.rcMonitor.right - 1 && frame.bottom >= info.rcMonitor.bottom - 1;
    // A fullscreen browser can retain WS_MAXIMIZE. Full monitor coverage still leaves the band unfilled.
    const bool black = eligible && !cloaked && !full && IsZoomed(safeTarget);
    return UpdateCurtainBounds(monitor, info, black);
}
}  // namespace otb
