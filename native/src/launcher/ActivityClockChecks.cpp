#include "launcher/ActivityChips.h"

#include <filesystem>
#include <fstream>
#include "activity/ClockControls.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/MovingPictureChecks.h"
#include "gfx/Surface.h"
#include "PanelProbe.h"
#include "ui/Style.h"
#include "core/CheckPart.h"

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

// The light along an answering assistant's chip, measured on the screen: how far it is behind the clock it is moved by.
void ActivityChips::CheckLight(auto& check, auto& pump) {
    constexpr int kLooks = 40;
    constexpr double kMostBehind = 60, kLookStep = .25;  // ms searched for the moment a picture belongs to
    HMONITOR monitor = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
    ActivityChips view([] { return Place{true, false, 0, 0, 600, 950}; }, [=] { return monitor; });
    view.fixedProbe = true;
    pump(1600);
    if (view.items.empty() || view.chips.empty()) return check(L"The row has a chip for the light", false);
    KillTimer(view.Handle(), 1);  // the list stays as it is made here
    view.items.resize(1);
    view.chips.resize(1);
    view.items[0].kind = activity::Kind::Claude;
    view.items[0].progress = -1;
    view.chips[0].w = 220;
    view.motions.clear();
    view.PlaceWindow();
    view.SetDiscTimer(true);
    view.Paint();
    pump(400);
    check(L"A resting row only moves the light's picture", view.lifted && FrameClock::Instance().Running(&view.discTimer));
    const float scale = view.surface->Scale();
    const Box box = view.Drawn(0);
    RECT at{};
    GetWindowRect(view.Handle(), &at);
    // Where MakeLifts lets the light run: from the lead to 16 before the end, its middle 2.75 above the foot.
    const float lead = view.LoadingLead(), track = (box.w - lead - 16) * scale, length = track * .34f;
    const int width = int(track), left = at.left + int(std::lround((box.x - view.host.x + lead) * scale)), row = at.top + int((box.y - view.host.y + box.h - 2.75f) * scale);
    double least = kMostBehind, worst = 0;
    int seen = 0;
    const unsigned drawn = Surface::drawings;
    for (int look = 0; look < kLooks; ++look) {
        pump(37);
        const auto pixels = ReadScreen({left, row, left + width, row + 1});
        const double now = FrameClock::Milliseconds();
        // The light has the assistant's colour, the track is grey.
        int first = -1, last = -1;
        for (int x = 0; x < width; ++x)
            if (std::abs(int(pixels[size_t(x)] >> 16 & 255) - int(pixels[size_t(x)] & 255)) > 48) first = first < 0 ? x : first, last = x;
        if (first < 0 || (first <= 2 && last >= width - 3)) continue;
        const float stands = first > 2 ? float(first) : float(last + 1) - length;
        double best = 1e9, lag = kMostBehind;
        for (double late = 0; late <= kMostBehind; late += kLookStep) {
            const double off = std::abs(LightAt(track, now - late) - stands);
            if (off < best) best = off, lag = late;
        }
        if (best > 2) lag = kMostBehind;  // it is nowhere the light was lately
        least = std::min(least, lag);
        worst = std::max(worst, lag);
        ++seen;
    }
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\light.png");
    char text[160];
    std::snprintf(text, sizeof(text), "light behind the clock: %.1f to %.1f ms in %d looks, %u drawings", least, worst, seen, Surface::drawings - drawn);
    Log("chips", text);
    check(L"The light on the screen is where the clock puts it", seen > kLooks / 2 && worst < kMostBehind);
    check(L"Nothing is drawn while only the light moves", Surface::drawings == drawn);
    // Folded to a round the chip has no bar, and no frame is asked for; grown again the light runs again.
    view.chips[0].w = kLoadingLeast / 2;
    view.PlaceWindow();
    view.Paint();
    pump(100);
    check(L"An answering assistant folded to a round asks for no frames", !FrameClock::Instance().Running(&view.discTimer));
    view.chips[0].w = 220;
    view.PlaceWindow();
    view.Paint();
    pump(100);
    check(L"Grown again its light runs again", view.lifted && FrameClock::Instance().Running(&view.discTimer) && !view.lifts.empty());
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
    if (check_part::Rest()) CheckClockRelease(check, pump);
    if (check_part::Screen()) {
        CheckLight(check, pump);
        CheckMovingPicture(check, pump);
        CheckHandover(check, pump);
    }
    activity::Probe(false);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"clock-view-checks.json") << report.Serialize();
    return passed;
}
}  // namespace otb
