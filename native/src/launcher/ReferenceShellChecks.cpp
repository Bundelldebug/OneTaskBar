#include "launcher/ReferenceShellChecks.h"

#include <cmath>
#include "PanelProbe.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "island/Island.h"
#include "launcher/Overview.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "gfx/ProbeScreen.h"

namespace otb {
namespace {
void DeliverReferenceShell(DWORD milliseconds) {
    const auto until = GetTickCount64() + milliseconds;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if ((message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST) ||
                (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) ||
                (message.message >= WM_POINTERUPDATE && message.message <= WM_POINTERLEAVE) || message.message == WM_TOUCH) {
                continue;
            }
            DispatchMessageW(&message);
        }
        Sleep(4);
    } while (GetTickCount64() < until);
    DwmFlush();
}
}

struct ReferenceShellChecks {
    Json& checks;
    bool passed = true;

    void Check(const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    }

private:
    void CheckMaximizedTarget(bool& notified, Island& view, MONITORINFO& info, HWND& target) {
        // Own popups retain the last external target. Use that real production branch with our owned target.
        view.UpdateSafeArea(view.Handle());
        Check(L"Maximized target paints the safe strip and notifies the topbar", IsZoomed(target) && view.safeBlack && notified &&
              view.safeCurtain && view.safeCurtain->Visible());
        if (view.safeCurtain) {
            RECT bounds{};
            GetWindowRect(view.safeCurtain->Handle(), &bounds);
            Check(L"Curtain matches the monitor and safe height at its actual DPI", bounds.left == info.rcMonitor.left &&
                  bounds.right == info.rcMonitor.right && bounds.top == info.rcMonitor.top &&
                  std::abs((bounds.bottom - bounds.top) / view.safeCurtain->Scale() - 32) < 1);
            Check(L"Black curtain passes pointer input through", (GetWindowLongPtrW(view.safeCurtain->Handle(), GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0);
            DeliverReferenceShell(120);
            Check(L"Maximized safe-area composition captured", SaveProbeWindow(view.safeCurtain->Handle(), DataFolder() + L"\\reference95-safe-maximized.png"));
        }
        view.UpdateSafeArea(view.Handle());
        Check(L"An owned popup keeps the maximized target", view.safeTarget == target && view.safeBlack);
        SetWindowLongPtrW(target, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_MAXIMIZE);
        SetWindowPos(target, nullptr, info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left,
                     info.rcMonitor.bottom - info.rcMonitor.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        view.UpdateSafeArea(view.Handle());
        Check(L"Fullscreen retaining WS_MAXIMIZE removes the black strip", IsZoomed(target) && !view.safeBlack && !notified &&
              (!view.safeCurtain || !view.safeCurtain->Visible()));
        SetWindowLongPtrW(target, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        view.UpdateSafeArea(view.Handle());
        Check(L"Ordinary borderless fullscreen also leaves the band unfilled", !view.safeBlack);
        SetWindowLongPtrW(target, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        ShowWindow(target, SW_RESTORE);
        SetWindowPos(target, nullptr, info.rcMonitor.left + 80, info.rcMonitor.top + 100, 640, 420, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        view.UpdateSafeArea(view.Handle());
        Check(L"Restoring a window keeps the safe area transparent", !view.safeBlack);
        ShowWindow(target, SW_MINIMIZE);
        view.UpdateSafeArea(view.Handle());
        Check(L"Minimized windows cannot keep a black curtain", !view.safeBlack);
        DestroyWindow(target);
        view.UpdateSafeArea(view.Handle());
        Check(L"Destroyed targets retire the black state", !view.safeBlack);
    }

    void CheckIslandInsets(bool& notified) {
        {
            Island view;
            view.fixedProbe = true;
            view.probeActivities = true;
            for (float inset : {0.f, 48.f}) {
                style::dockInset = inset;
                for (bool squircle : {false, true}) {
                    view.squircled = squircle;
                    const auto shape = view.TargetShape(Island::Content{});
                    Check(L"Mac and squircle pills centre in the actual reserved safe height",
                          std::abs((shape.top + shape.bottom) / 2 - view.SafeAreaHeight() / 2) < .01f);
                }
            }
            style::dockInset = 32;
            const auto monitor = MonitorFromWindow(view.Handle(), MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(monitor, &info);
            HWND target = CreateWindowExW(0, L"Static", L"One TaskBar owned safe-area target", WS_OVERLAPPEDWINDOW,
                                          info.rcMonitor.left + 100, info.rcMonitor.top + 100, 640, 420, nullptr, nullptr,
                                          GetModuleHandleW(nullptr), nullptr);
            Check(L"Safe-area target is an owned window", target != nullptr);
            Island::holdsBand = true;
            view.safeTarget = target;
            ShowWindow(target, SW_SHOWMAXIMIZED);
            SetWindowPos(target, nullptr, info.rcMonitor.left, info.rcMonitor.top + 80,
                         info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top - 80,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            CheckMaximizedTarget(notified, view, info, target);
            view.WatchSafeArea(true);
            Check(L"Safe-area tracking installs event hooks", view.safeHooks.size() == 3);
            view.WatchSafeArea(false);
            Check(L"Retiring safe-area tracking releases its hooks and queued flag", view.safeHooks.empty() && !view.safeQueued);
            Island::holdsBand = false;
        }
    }

public:

    void SafeArea() {
        const bool oldBand = Island::holdsBand;
        const float oldInset = style::dockInset;
        auto oldChanged = std::move(Island::safeAreaChanged);
        bool notified = false;
        Island::holdsBand = false;
        Island::safeAreaChanged = [&](bool black) { notified = black; };
        CheckIslandInsets(notified);
        Island::holdsBand = oldBand;
        Island::safeAreaChanged = std::move(oldChanged);
        style::dockInset = oldInset;
    }

private:
    void CheckOverviewCache(auto& view, auto& card) {
        Check(L"Overview caches the owned source dimensions", SUCCEEDED(DwmQueryThumbnailSourceSize(card.thumbnail, &card.sourceSize)) &&
              card.sourceSize.cx > 0 && card.sourceSize.cy > 0);
        view.cards.push_back(card);
        view.spots.push_back({D2D1::RectF(0, 0, 1000, 1000), Overview::kCard});
        view.Apply(.08);
        const auto opening = view.progress;
        Check(L"Overview moves through a genuine intermediate state and gates input", opening > 0 && opening < 1 && view.HitTest(450, 300) == Overview::kNone);
        DeliverReferenceShell(120);
        Check(L"Intermediate live overview thumbnail captured", SaveProbeWindow(view.Handle(), DataFolder() + L"\\reference95-overview-opening.png"));
        view.Dismiss();
        FrameClock::Instance().Stop(&view);
        Check(L"Overview dismissal starts from the current pose", view.leaving && view.from == opening);
        view.Apply(.2);
        Check(L"Reversed overview moves toward its original window", view.progress < opening && view.HitTest(450, 300) == Overview::kNone);
        view.leaving = false;
        view.from = view.progress;
        view.Apply(1);
        Check(L"Settled overview restores card input", view.progress == 1 && view.HitTest(450, 300) == Overview::kCard);
        DeliverReferenceShell(120);
        Check(L"Settled live overview thumbnail captured", SaveProbeWindow(view.Handle(), DataFolder() + L"\\reference95-overview-settled.png"));
        RECT bounds{};
        GetWindowRect(view.Handle(), &bounds);
        HDC screen = probe_screen::Read();
        const auto pixel = GetPixel(screen, bounds.left + LONG(450 * view.surface.Scale()), bounds.top + LONG(295 * view.surface.Scale()));
        ReleaseDC(nullptr, screen);
        Check(L"The live thumbnail actually presents the owned green source", pixel != CLR_INVALID && GetGValue(pixel) > 150 &&
              GetRValue(pixel) < 100 && GetBValue(pixel) < 150);
        view.HideNow();
        Check(L"Hiding overview retires live thumbnails and animation", view.cards.empty() && !view.surface.Visible() && !FrameClock::Instance().Running(&view));
    }

public:

    void OverviewFooter() {
        Overview view;
        view.probing = true;
        view.desktops.resize(2);
        view.desktops[0].name = L"Desktop 1";
        view.desktops[1].name = L"Desktop 2";
        MONITORINFO info{sizeof(info)};
        info.rcMonitor = {0, 0, 2560, 1440};
        info.rcWork = {0, 0, 2560, 1372};
        Check(L"Overview counts the bottom dock reservation only once",
              Overview::ContentHeight(info, 1, 68) == 1372);
        info.rcMonitor = {-1920, -240, 0, 840};
        info.rcWork = info.rcMonitor;
        Check(L"Floating dock clears the footer on a scaled secondary monitor",
              Overview::ContentHeight(info, 1.5f, 84) == 636);
        info.rcWork.bottom -= 150;
        Check(L"Overview respects a larger work area inset",
              Overview::ContentHeight(info, 1.5f, 42) == 620);
        info.rcMonitor = info.rcWork = {0, 0, 960, 640};
        Check(L"Side docks do not consume bottom space", Overview::ContentHeight(info, 1, 0) == 640);
        view.width = 960;
        view.height = Overview::ContentHeight(info, 1, 68);
        const float scale = view.surface.Scale();
        view.surface.Place(80, 80, int(view.width * scale), int(640 * scale));
        view.surface.Show();
        for (double phase : {0., 1.}) {
            view.progress = phase;
            view.Render();
            int clear = 0;
            for (const auto& [box, id] : view.spots) {
                if (id != Overview::kRemove && id != Overview::kSwitch && id != Overview::kDismiss) continue;
                if (box.bottom <= 572 && (phase == 0 ||
                    view.HitTest((box.left + box.right) / 2, (box.top + box.bottom) / 2) == id)) ++clear;
            }
            Check(phase == 0 ? L"All entering actions clear the dock" : L"All settled actions are clickable above the dock", clear == 3);
        }
        DeliverReferenceShell(100);
        Check(L"Overview footer captured", SaveProbeWindow(view.Handle(), DataFolder() + L"\\overview-footer.png"));
        view.HideNow();
    }

    void OverviewMotion() {
        Overview view;
        MONITORINFO info{sizeof(info)};
        const auto monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(monitor, &info);
        view.surface.UseMonitorDpi(monitor);
        view.surface.Place(info.rcMonitor.left + 120, info.rcMonitor.top + 120, 960, 640);
        view.surface.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x182A3A)); });
        view.surface.Show();
        view.probing = true;
        Surface source(L"One TaskBar owned overview source", false);
        source.Place(info.rcMonitor.left + 100, info.rcMonitor.top + 180, 360, 240);
        source.Draw([](ID2D1DeviceContext* context) { context->Clear(D2D1::ColorF(0x26D46C)); });
        source.Show();
        SetWindowPos(view.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        Overview::Card card;
        card.image = D2D1::RectF(350, 220, 550, 370);
        card.origin = RECT{20, 40, 380, 280};
        const auto registered = DwmRegisterThumbnail(view.Handle(), source.Handle(), &card.thumbnail);
        Check(L"Overview registers a real owned DWM source", SUCCEEDED(registered) && card.thumbnail);
        if (card.thumbnail) {
            CheckOverviewCache(view, card);
        }
        source.Hide();
        view.HideNow();
    }
};

bool RunReferenceShellChecks(Json& checks) {
    ReferenceShellChecks fixture{checks};
    fixture.SafeArea();
    fixture.OverviewMotion();
    fixture.OverviewFooter();
    return fixture.passed;
}
}
