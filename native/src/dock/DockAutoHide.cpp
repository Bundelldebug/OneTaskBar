// With the taskbar set to hide automatically (C# DockHost.UpdateVisibility / Reveal / AnimateAutoHide), the dock
// reserves nothing, goes away 900 ms after it stops being used and comes back when the pointer touches the 2 px strip
// at the screen's edge (DockRevealEdge): 230 ms in, 160 ms out, fading while it moves 8 DIP. The checks run only while
// it shows.
#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "dock/Dock.h"
#include "launcher/FolderPanel.h"
#include "launcher/GroupPanel.h"
#include "gfx/FrameClock.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr wchar_t kEdgeClass[] = L"OneTaskBar.Native.RevealEdge";
constexpr ULONGLONG kHideDelay = 900;
}  // namespace

LRESULT CALLBACK Dock::EdgeProcedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_MOUSEMOVE) {
        if (auto* dock = reinterpret_cast<Dock*>(GetWindowLongPtrW(window, GWLP_USERDATA))) {
            dock->Select();
            dock->Reveal();
        }
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void Dock::ConfigureAutoHideEdge() {
    if (!edge) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW type{sizeof(type)};
            type.lpfnWndProc = &Dock::EdgeProcedure;
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = kEdgeClass;
            registered = RegisterClassExW(&type) != 0;
        }
        edge = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kEdgeClass, L"One TaskBar · reveal edge",
                               WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (edge) {
            SetWindowLongPtrW(edge, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
            SetLayeredWindowAttributes(edge, 0, 1, LWA_ALPHA);  // all but invisible, yet it takes the pointer
        }
    }
    Layout();
    usedAt = GetTickCount64();
    SetTimer(apps.Handle(), kAutoHideTimer, 150, nullptr);
}

// The places of the pieces while they show, for whoever tells when a window comes to lie over them. The windows themselves
// stand a little lower while the dock is away.
void Dock::WatchCover() {
    RECT places[3];
    size_t count = 0;
    if (autoHide && hideCovered) {
        const float scale = apps.Scale();
        const std::pair<Surface*, int> pieces[] = {{&start, startTop}, {&apps, pillTop}, {&status, style::DockVertical() ? sideStatusTop : pillTop}};
        for (const auto& [piece, top] : pieces) {
            RECT box;
            if ((style::companionBar && piece == &status) || !GetWindowRect(piece->Handle(), &box) || IsRectEmpty(&box)) continue;
            const int left = style::DockVertical() ? sideLeft + (piece == &start ? int(2 * scale) : 0) : int(box.left);
            places[count++] = RECT{left, top, left + box.right - box.left, top + box.bottom - box.top};
        }
    }
    if (!count) covered = false;
    otb_cover_watch(apps.Handle(), kCoveredMessage, places, count);
}

void Dock::CoverChanged(bool now) {
    if (!autoHide || !hideCovered) return;
    covered = now;
    if (concealedFull || concealedTray) return;
    if (!covered) {
        if (away) Present(true);
        return;
    }
    // Soon, but not while a window is only drawn across it.
    usedAt = GetTickCount64() - kHideDelay + 300;
    SetTimer(apps.Handle(), kAutoHideTimer, 150, nullptr);
}

void Dock::SetAutoHide(bool value) {
    value = value && displayApps;
    if (value == autoHide) return;
    autoHide = value;
    if (autoHideMirror) autoHideMirror(value);
    Log("dock", value ? "auto-hide on" : "auto-hide off");
    if (autoHide) {
        ConfigureAutoHideEdge();
    } else {
        KillTimer(apps.Handle(), kAutoHideTimer);
        if (edge) DestroyWindow(edge);
        edge = nullptr;
        away = false;
        FrameClock::Instance().Stop(&slideAway);
        presence = 1;
        ApplyPresence();
        Layout();
        if (!concealedFull && !concealedTray) {
            if (displayApps) apps.Show();
            ShowSides();
        }
        if (shownChanged) shownChanged(true);
    }
    WatchCover();
}

void Dock::Reveal() {
    if (Origin() != this) {
        Origin()->Reveal();
        return;
    }
    if (!autoHide || concealedFull || concealedTray) return;
    usedAt = GetTickCount64();
    SetTimer(apps.Handle(), kAutoHideTimer, 150, nullptr);
    if (!away) return;
    Present(true);
}

void Dock::RevealFullscreen() {
    if (Origin() != this) {
        Origin()->RevealFullscreen();
        return;
    }
    if (concealedTray) return;
    if (!concealedFull) {
        Reveal();
        return;
    }
    fullRevealAt = GetTickCount64();
    usedAt = fullRevealAt;
    if (!fullRevealed) {
        fullRevealed = true;
        presence = 0.f;
        Present(true);
    } else if (away) {
        Present(true);
    }
    // Keep the revealed dock above the fullscreen window without stealing focus from Start/Search.
    for (Surface* piece : {&start, &apps, &status}) {
        if (style::companionBar && piece == &status) continue;
        if (piece->Visible()) {
            SetWindowPos(piece->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    SetTimer(apps.Handle(), kAutoHideTimer, 80, nullptr);
}

bool Dock::Busy() {
    if (pressed >= 0 || statusDown >= 0 || startDown || menuOpen || stopAt || !dragKey.empty() || previews.Visible() || (overflow && overflow->Visible()) || (folder && folder->Visible()) || (group && group->Visible())) return true;
    return panelsOpen && panelsOpen();
}

bool Dock::InUse() {
    // C# InUse: a press, a drag, a menu, the previews, an open panel, or the pointer within 12 of the dock.
    if (Busy()) return true;
    if (away) return false;
    RECT left, right;
    if(style::companionBar) {
        if(!GetWindowRect(apps.Handle(),&left))return false;
        right=left;
    }else if(!GetWindowRect(start.Handle(),&left)||!GetWindowRect(status.Handle(),&right))return false;
    const float scale=apps.Scale();
    const LONG y=right.top;
    RECT area{left.left - LONG(12 * scale),y-LONG(12*scale),right.right+LONG(12*scale),y+LONG(56*scale)};
    POINT pointer;
    return GetCursorPos(&pointer) && PtInRect(&area, pointer);
}

void Dock::CheckAutoHide() {
    if (fullRevealed) {
        if (!concealedFull || concealedTray) {
            fullRevealed = false;
            if (!autoHide) KillTimer(apps.Handle(), kAutoHideTimer);
            return;
        }
        const ULONGLONG now = GetTickCount64();
        // A press on an icon closes the panel first: the dock has to be there when the button is let go. A pointer left
        // lying on it (a game hides its own) keeps it for two seconds only.
        POINT pointer{};
        if (GetCursorPos(&pointer) && (pointer.x != restPoint.x || pointer.y != restPoint.y)) {
            restPoint = pointer;
            pointerMovedAt = now;
        }
        if (Busy() || (now - pointerMovedAt < 2000 && InUse())) {
            usedAt = now;
            return;
        }
        // Grace period right after shortcut press while Start/Search finishes opening, then glide back down cleanly.
        const ULONGLONG grace = (now - fullRevealAt < 350) ? 350 : 120;
        if (now - usedAt >= grace) {
            fullRevealed = false;
            Present(false);
        }
        return;
    }
    if (!autoHide || away || concealedFull || concealedTray) {
        KillTimer(apps.Handle(), kAutoHideTimer);
        return;
    }
    if (hideCovered && !covered) {
        // Nothing to look at until a window comes: CoverChanged sets the timer again.
        KillTimer(apps.Handle(), kAutoHideTimer);
        usedAt = GetTickCount64();
        return;
    }
    if (InUse()) usedAt = GetTickCount64();
    else if (GetTickCount64() - usedAt >= kHideDelay) Present(false);
}

void Dock::AnimatePresence() {
    auto finish = [this] {
        if (!away) return;
        start.Hide();
        apps.Hide();
        if (!style::companionBar || !companionStatusScene) status.Hide();
        if (edge && autoHide && !concealedFull && !concealedTray) ShowWindow(edge, SW_SHOWNOACTIVATE);
    };
    if (!presenceTween.Moving()) {
        presence = presenceTween.value;
        ApplyPresence();
        finish();
        return;
    }
    FrameClock::Instance().Run(&slideAway, [this, finish](double seconds) {
        presenceTween.Step(seconds);
        presence = presenceTween.value;
        ApplyPresence();
        if (presenceTween.Moving()) return true;
        finish();
        return false;
    });
}

void Dock::Present(bool show) {
    if (!show) SettleRow();
    away = !show;
    if (show) {
        if (edge) ShowWindow(edge, SW_HIDE);
        presence = std::min(presence, 1.f);
        ApplyPresence();
        if (displayApps) apps.Show();
        ShowSides();
        if (shownChanged) shownChanged(true);
    } else {
        previews.Close();
        if (overflow) overflow->Close();
        HideTip();
        KillTimer(apps.Handle(), kAutoHideTimer);
        if (shownChanged) shownChanged(false);
    }
    if(style::companionBar&&lowerLaneChanged)lowerLaneChanged();
    presenceTween = Tween{};
    presenceTween.value = presence;
    const double dur = concealedFull ? (show ? .24 : .20) : (show ? .23 : .16);
    presenceTween.Start(show ? 1.f : 0.f, dur, 1);
    return AnimatePresence();
}

void Dock::ApplyPresence() {
    float scale = apps.Scale();
    const float travel = concealedFull ? 18.f : 8.f;
    int shift = int((1 - presence) * travel * scale + .5f) * (style::DockAtTop() ? -1 : 1);
    struct Piece {
        Surface* surface;
        int top;
    } pieces[] = {{&start, startTop}, {&apps, pillTop}, {&status, pillTop}};
    for (const auto& piece : pieces) {
        if(style::companionBar&&piece.surface==&status)continue;
        RECT box;
        if (!GetWindowRect(piece.surface->Handle(), &box)) continue;
        if (style::DockVertical()) {
            int x = sideLeft + int((1 - presence) * 8 * scale + .5f) * (style::dockEdge == 0 ? -1 : 1);
            if (piece.surface == &start) x += int(2 * scale);
            int y = piece.surface == &start ? startTop : piece.surface == &status ? sideStatusTop : pillTop;
            SetWindowPos(piece.surface->Handle(), nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            SetWindowPos(piece.surface->Handle(), nullptr, box.left, piece.top + shift, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        piece.surface->SetContentMotion(presence, 1, .5f, .5f, 0);
        piece.surface->SetPlateOpacity(presence);
        piece.surface->SetBackdropOpacity(presence);
    }
}

}  // namespace otb
