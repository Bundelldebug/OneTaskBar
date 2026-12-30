#include "launcher/ActivityChips.h"

#include <filesystem>
#include <fstream>
#include "activity/ClockControls.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "PanelProbe.h"
#include "ui/Style.h"

namespace otb {
void ActivityChips::CheckChipRefresh(auto& check, auto& pump, auto& view, int& commands, int& opened, auto& last,
    auto& press) {
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\clock-compact.png");
    const auto tapped = press(kChip);
    check(L"Compact chip receives a tap and enters expanded state", tapped != -1 && view.Expanded());
    pump(550);
    check(L"Tap expansion remains open after clock refresh", view.Expanded() && view.card.h == 108 && view.card.w == 357);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\tap-expanded.png");
    check(L"Expanded source keeps its original chip hit area", press(kChip) != -1 && view.folding);
    pump(100);
    check(L"Original chip tap starts a visible fold", view.grow > 0 && view.grow < 1);
    pump(550);
    check(L"Original chip tap finishes folding", !view.Expanded());
    check(L"Folded source can open again", press(kChip) != -1 && view.Expanded());
    pump(550);
    const auto nextTap = press(kChip + 1);
    check(L"Switching activities starts folding instead of replacing instantly", nextTap != -1 && view.folding && !view.pendingOpen.empty());
    pump(100);
    check(L"Switch retains an intermediate animated card", view.grow > 0 && view.grow < 1);
    pump(1100);
    check(L"Switch finishes by expanding the requested source", view.Expanded() && view.items[size_t(view.open)].kind == activity::Kind::Stopwatch && view.pendingOpen.empty());
    view.Fold();
    pump(450);
    view.ProbeOpen(0);
    pump(550);
    bool openButton = false;
    for (const auto& spot : view.spots) openButton = openButton || spot.id == kOpen;
    check(L"Expanded Clock uses direct controls without app-open button", !openButton && view.card.h == 108 && view.card.w == 357);
    check(L"Pause button routes to clock command", press(kToggle) != -1 && commands == 1 && last == activity::Control::Toggle);
    check(L"Cancel routes to real reset rather than dismiss", press(kReset) != -1 && commands == 2 && last == activity::Control::Reset);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\clock-card.png");
    view.Fold();
    view.Refresh();
    pump(450);  // The PR now animates folding; hold the settled compact chip.
    const auto held = press(kChip, false);
    pump(620);
    check(L"Holding compact chip opens source once", held != -1 && opened == 1 && !view.Expanded());
    SendMessageW(view.Handle(), WM_LBUTTONUP, 0, held);
}

LPARAM ActivityChips::CheckClockBox(auto& view, int& id, bool& up) {
    for (auto it = view.spots.rbegin(); it != view.spots.rend(); ++it) {
        if (it->id != id) continue;
        const auto box = it->rect;
        const LPARAM position = MAKELPARAM(int((box.left + box.right) / 2 * view.surface->Scale()), int((box.top + box.bottom) / 2 * view.surface->Scale()));
        SendMessageW(view.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, position);
        if (up) SendMessageW(view.Handle(), WM_LBUTTONUP, 0, position);
        return position;
    }
    return LPARAM(-1);
}

void ActivityChips::CheckHoldRelease(auto& check, auto& pump, ActivityChips& view, auto& press, const int& opened) {
    check(L"Release after long press cannot expand", opened == 1 && !view.Expanded());
    const auto moving = press(kChip, false);
    SendMessageW(view.Handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(2000, 2000));
    pump(600);
    SendMessageW(view.Handle(), WM_CANCELMODE, 0, 0);
    check(L"Moving finger cancels long press", moving != -1 && opened == 1 && view.heldIndex == -1);
    press(kChip, false);
    view.Fold();
    pump(600);
    check(L"Retired hold cannot open an app", opened == 1 && view.heldIndex == -1);
}

void ActivityChips::CheckClockRelease(auto& check, auto& pump) {
    {
        HMONITOR monitor = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
        ActivityChips view([] { return Place{true, false, 0, 0, 600, 950}; }, [=] { return monitor; });
        view.fixedProbe = true;
        int commands = 0, opened = 0;
        activity::Control last = activity::Control::Lap;
        view.probeControl = [&](const auto&, auto action) { ++commands; last = action; };
        view.probeOpen = [&](const auto&) { ++opened; };
        auto press = [&](int id, bool up = true) {
            return CheckClockBox(view, id, up);
        };
        pump(450);
        if (!view.items.empty() && !view.stack) {
            auto& motion = view.motions[activity::Key(view.items.front())];
            motion.appear = 0;
            motion.appearTime = FrameClock::Paced() - 2;
            bool moving = false;
            double seconds = .1;
            view.StepMotions(seconds, moving);
            check(L"Delayed first frame preserves chip arrival", moving && motion.appear > 0 && motion.appear < .5f);
            view.Animate();
            pump(450);
        }
        CheckChipRefresh(check, pump, view, commands, opened, last, press);
        CheckHoldRelease(check, pump, view, press, opened);
        view.ProbeOpen(1);
        pump(500);
        check(L"Stopwatch exposes lap control", press(kLap) != -1 && commands == 3 && last == activity::Control::Lap);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\stopwatch-card.png");
        RECT target{};
        check(L"Visible Clock chip supplies flight origin", view.FlightTarget(monitor, target) && target.right > target.left);
        check(L"Stopwatch also folds from its original chip", press(kChip + 1) != -1 && view.folding);
        pump(550);
        check(L"Stopwatch finishes folding from its original chip", !view.Expanded());
    }
}

bool ActivityChips::CheckClock() {
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto pump = [](DWORD length) {
        const auto end = GetTickCount64() + length;
        do {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
            Sleep(4);
        } while (GetTickCount64() < end);
    };
    activity::Probe(true);
    CheckClockRelease(check, pump);
    activity::Probe(false);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"clock-view-checks.json") << report.Serialize();
    return passed;
}
}  // namespace otb
