#include "dock/CompanionFullscreen.h"
#include "dock/TopBar.h"
#include "dock/BarWidgets.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
void TopBar::CreateFullscreenSource(auto& expect, const HMONITOR& monitor, const RECT& m) {
    Surface source(L"One TaskBar owned fullscreen monitor fixture", false);
    source.Place(m.left, m.top, m.right - m.left, m.bottom - m.top);
    source.Show();
    expect(companion_fullscreen::CoversMonitor(source.Handle(), monitor, true),
           "real owned full-monitor client and frame are recognized without changing foreground");
    SetWindowLongPtrW(source.Handle(), GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_MAXIMIZE | WS_VISIBLE);
    SetWindowPos(source.Handle(), nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE |
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    expect(IsWindowVisible(source.Handle()) && IsZoomed(source.Handle()) &&
           !companion_fullscreen::CoversMonitor(source.Handle(), monitor, true),
           "monitor-sized maximized outer frame alone does not obscure the companion");
    source.Hide();
    expect(!companion_fullscreen::CoversMonitor(source.Handle(), monitor, true), "a hidden window is not fullscreen");
}

void TopBar::CheckFullscreenExit(auto& expect, auto& settings, auto& bar, float& opacity, bool& parked, bool& input,
    auto& all) {
    expect(all(false) && opacity == 0 && parked && !bar.HomeInMotion(),
           "settled fullscreen parks the bar, both shelves and the expanded Home even after a placement refresh");
    bar.SetFullscreenScene(false);
    FrameClock::Instance().Stop(&bar.fullscreenMotion);
    expect(all(true) && opacity == 0 && !input && !parked,
           "leaving fullscreen restores native hosts at zero opacity before revealing");
    bar.StepFullscreenScene(.17);
    const auto incoming = bar.fullscreenMotion;
    bar.SetFullscreenScene(true);
    FrameClock::Instance().Stop(&bar.fullscreenMotion);
    expect(bar.fullscreenMotion.value == incoming.value && bar.fullscreenMotion.velocity == incoming.velocity,
           "fullscreen reentry reverses the same incoming scene instead of flashing");
    bar.StepFullscreenScene(.34);
    settings.Set("Animations", Json::Of(false));
    if (data::Save(L"settings.json", settings)) {
        style::Reload();
        bar.SetFullscreenScene(false);
        expect(all(true) && input && opacity == 1 && !bar.fullscreenMotion.moving, "fullscreen reveal respects reduced motion");
        bar.SetFullscreenScene(true);
        expect(all(false) && parked && !bar.fullscreenMotion.moving, "fullscreen conceal respects reduced motion");
    } else expect(false, "save the isolated reduced-motion configuration");
    bar.fullscreenPresentation = {};
}

void TopBar::CheckFullscreenInput(auto& bar, auto& left, auto& right, float& opacity, bool& input, bool& parked) {
    bar.fullscreenPresentation = [&](float alpha, bool receives, bool hidden) {
        opacity = alpha;
        input = receives;
        parked = hidden;
        left.SetUpperFullscreenPresentation(alpha, receives, hidden);
        right.SetUpperFullscreenPresentation(alpha, receives, hidden);
    };
}

bool TopBar::SetFullscreenFixture(auto& settings) {
    settings.Set("TopBarWidgets", Json::Of(std::wstring(L"system,world")));
    settings.Set("TopBarWidgetsRight", Json::Of(std::wstring(L"world")));
    settings.Set("Animations", Json::Of(true));
    if (!data::Save(L"settings.json", settings)) return true;
    style::Reload();
    return false;
}

void TopBar::CheckInterruptedTransition(auto& expect, auto& bar, float& opacity, bool& input, bool& parked, auto& all) {
    bar.StepFullscreenScene(.48);
    expect(all(true) && input && opacity == 1 && !parked,
           "after interrupted fullscreen the Home and shelves return with no native retirement");

    bar.SetFullscreenScene(true);
}

void TopBar::CheckFullscreenFootprint(auto& expect, auto& bar, auto& left, auto& right, float& opacity, bool& input,
    bool& parked, auto& all, auto& hit) {
    bar.StepFullscreenScene(.08);
    RECT footprint{};
    bar.glance->VisibleFootprint(footprint);
    POINT centre{(footprint.left + footprint.right) / 2, (footprint.top + footprint.bottom) / 2};
    expect(!input && !parked && opacity > 0 && opacity < 1 && all(true) &&
           SendMessageW(bar.glance->Handle(), WM_NCHITTEST, 0, MAKELPARAM(centre.x, centre.y)) == HTTRANSPARENT &&
           hit(left.Handle()) == HTTRANSPARENT && hit(right.Handle()) == HTTRANSPARENT,
           "fullscreen in-flight scene fades all faces and immediately disables input");
}

void TopBar::ExerciseFullscreenPresentation(auto& expect, auto& settings, auto& bar, auto& upper) {
    BarWidgets left(true, [&](RECT& lane) {return upper(false, lane);}, BarWidgets::Slot::Left);
    BarWidgets right(true, [&](RECT& lane) {return upper(true, lane);}, BarWidgets::Slot::Right);
    left.Place();
    right.Place();
    float opacity = -1;
    bool input = false, parked = false;
    CheckFullscreenInput(bar, left, right, opacity, input, parked);
    const auto all = [&](bool shown) {
        return bool(IsWindowVisible(bar.LeftWindow())) == shown && bool(IsWindowVisible(bar.glance->Handle())) == shown &&
               bool(IsWindowVisible(left.Handle())) == shown && bool(IsWindowVisible(right.Handle())) == shown;
    };
    const auto hit = [](HWND window) {
        RECT r{};
        GetWindowRect(window, &r);
        return SendMessageW(window, WM_NCHITTEST, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
    };
    expect(all(true) && hit(left.Handle()) == HTCLIENT && hit(right.Handle()) == HTCLIENT,
           "companion and both real upper shelf HWNDs start visible and interactive");
    bar.ShowReferenceHome(true, true);
    bar.SetFullscreenScene(true);
    FrameClock::Instance().Stop(&bar.fullscreenMotion);
    CheckFullscreenFootprint(expect, bar, left, right, opacity, input, parked, all, hit);

    const auto outgoing = bar.fullscreenMotion;
    const float before = opacity;
    bar.SetFullscreenScene(false);
    FrameClock::Instance().Stop(&bar.fullscreenMotion);
    expect(bar.fullscreenMotion.value == outgoing.value && bar.fullscreenMotion.velocity == outgoing.velocity &&
           opacity == before && all(true), "rapid fullscreen reversal preserves the current opacity and direction");
    CheckInterruptedTransition(expect, bar, opacity, input, parked, all);
    FrameClock::Instance().Stop(&bar.fullscreenMotion);
    bar.StepFullscreenScene(.34);
    left.Place(); right.Place();
    CheckFullscreenExit(expect, settings, bar, opacity, parked, input, all);
}

bool TopBar::CheckFullscreenScene(std::string& report) {
    bool ok = true;
    const auto expect = [&](bool value, const char* name) {
        report += std::string(value ? "PASS " : "FAIL ") + name + "\n";
        ok &= value;
    };
    const auto monitor = style::DockMonitor();
    MONITORINFO screen{sizeof(screen)};
    if (!GetMonitorInfoW(monitor, &screen)) return false;
    const RECT m = screen.rcMonitor;
    const HWND previous = GetForegroundWindow();
    {
        CreateFullscreenSource(expect, monitor, m);
    }
    Json original;
    if (!data::Load(L"settings.json", original)) return false;
    auto settings = original;
    if (SetFullscreenFixture(settings)) return false;
    {
        TopBar bar(false);
        bar.probe = true;
        const auto upper = [&](bool right, RECT& lane) {
            if (!IsWindowVisible(bar.LeftWindow())) return false;
            const LONG middle = (m.left + m.right) / 2;
            lane = {right ? middle + 180 : m.left + 20, m.top + 8, right ? m.right - 20 : middle - 180, m.top + 52};
            return true;
        };
        ExerciseFullscreenPresentation(expect, settings, bar, upper);
    }
    const bool restored = data::Save(L"settings.json", original);
    style::Reload();
    expect(restored && previous == GetForegroundWindow(), "fullscreen fixture restores isolated data and retains foreground");
    return ok;
}
}  // namespace otb
