#include "settings/SettingsWindow.h"
#include "settings/SettingsLayout.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "PanelProbe.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace otb {
using namespace settings;
using namespace settings::layout;
namespace {
void Advance(DWORD milliseconds) {
    ULONGLONG end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(6);
    }
}
}

void SettingsWindow::CheckMotionSpeed(auto& fixture, bool& passed, auto& frames, auto& record, auto& window, bool& fluid,
    auto& capture) {
    window.Dismiss();
    record(L"Disabled animations hide immediately", !window.surface.Visible());
    if (fluid) {
        fixture.Set("Animations", Json::Of(true));
        // The same 200 ms of real time moves the arrival about four times as far at 200% as at 50%.
        auto arrivalAt = [&](double percent) {
            fixture.Set("FluidSpeedPercent", Json::Of(percent));
            passed = data::Save(L"settings.json", fixture) && passed;
            window.Open();
            Advance(200);
            double arrival = window.view.arrival;
            window.Hide();
            return arrival;
        };
        double slow = arrivalAt(50), fast = arrivalAt(200);
        Json speed = Json::Object();
        speed.Set("name", Json::Of(std::wstring(L"speed")));
        speed.Set("arrivalAt50", Json::Of(slow));
        speed.Set("arrivalAt200", Json::Of(fast));
        frames.Push(std::move(speed));
        record(L"The Fluid speed setting changes how fast the arrival runs", slow > 0 && fast > slow * 2.5);
    }
    fixture.Set("UIVersion", Json::Of(95.0));
    record(L"Classic UI fixture saved", data::Save(L"settings.json", fixture));
    window.Open();
    Advance(60);
    capture(L"settings-classic-95");
    // The Fluid groups live on the 모양 page now and keep the Fluid-only visibility.
    const int lookIndex = window.SectionIndex(L"뒤쪽 글로우");
    bool glowHidden = false;
    if (lookIndex >= 0)
        for (const auto& block : window.sections[size_t(lookIndex)].blocks)
            if (block.kind == settings::Kind::Glow) glowHidden = block.visible && !block.visible();
    record(L"UI 9.5 does not show Fluid settings or animation", !style::Fluid() && glowHidden && window.view.arrival >= 1.1);
    window.Hide();
}

void SettingsWindow::CheckSearchTransition(auto& fixture, auto& record, auto& window, bool& fluid, auto& capture) {
    // A search for one setting: the results list, then the page scrolled to it with its light.
    window.search.SetText(L"초 표시");
    window.Search();
    Advance(200);
    capture(L"settings-search-results");
    if (!window.settingMatches.empty()) window.Jump(window.settingIndex[size_t(window.settingMatches.front())]);
    Advance(450);
    capture(L"settings-search-jump");
    Advance(1800);
    window.search.SetText(L"");
    window.Search();
    Advance(100);
    fixture.Set("UITheme", Json::Of(2.0));
    record(L"Dark fixture saved", data::Save(L"settings.json", fixture));
    window.Reload();
    Advance(100);
    capture(L"settings-dark");
    record(L"Dark mode uses light text", window.palette.text.r > .8f && window.palette.text.g > .8f);
    window.Dismiss();
    record(L"Dismissal animates while transitions are on", style::Animations() ? window.surface.Visible() && window.closing >= 0 : !window.surface.Visible());
    Advance(280);
}

void SettingsWindow::SaveSettingsFrame(bool& passed, auto& frames, auto& window, const wchar_t*& name) {
    bool saved = SaveProbeWindow(window.Handle(), DataFolder() + L"\\" + name + L".png");
    Json frame = Json::Object();
    frame.Set("name", Json::Of(std::wstring(name)));
    frame.Set("arrivalSeconds", Json::Of(window.view.arrival));
    frame.Set("opacity", Json::Of(double(window.shownOpacity)));
    frame.Set("saved", Json::Of(saved));
    frames.Push(std::move(frame));
    passed = saved && passed;
}

bool SettingsWindow::RestoreMotionFixture(auto& original, bool& passed, auto& checks, auto& frames, auto& record) {
    bool restored = data::Save(L"settings.json", original) && Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize();
    style::Reload();
    record(L"Original isolated settings restored", restored);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("frames", std::move(frames));
    report.Set("scope", Json::Of(std::wstring(L"Actual own-window animation clock and screenshots, isolated preferences, no global input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"settings-motion.json", std::ios::binary) << report.Serialize();
    return passed;
}

void SettingsWindow::CheckFluidArrival(auto& record, bool& fluid, auto& capture, auto& rightTargets) {
    Advance(120);
    capture(L"settings-arrival-120");
    record(L"An arriving Fluid card cannot receive input before it is visible", !fluid || rightTargets() == 0);
    Advance(180);
    capture(L"settings-arrival-300");
    Advance(260);
    capture(L"settings-arrival-560");
    Advance(850);
    capture(L"settings-arrival-settled");
}

void SettingsWindow::CheckPageTransition(auto& record, auto& capture, auto& rightTargets) {
    record(L"A page change has no targets with stale animated coordinates", rightTargets() == 0);
    Advance(300);
    capture(L"settings-page-300");
    Advance(1100);
    capture(L"settings-page-settled");
}

void SettingsWindow::CheckSettledTargets(auto& fixture, bool& passed, auto& frames, auto& record) {
    SettingsWindow window;
    window.action = [](const std::string&, int) { return std::wstring(); };
    window.state = [](const std::string&) { return false; };
    window.Open();
    SetWindowPos(window.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    bool fluid = style::Fluid();
    auto capture = [&](const wchar_t* name) {
        SaveSettingsFrame(passed, frames, window, name);
    };
    auto rightTargets = [&] {
        return std::count_if(window.spots.begin(), window.spots.end(), [](const Spot& spot) {
            return spot.rect.left >= kPageLeft && spot.rect.top >= kBody;
        });
    };
    CheckFluidArrival(record, fluid, capture, rightTargets);
    record(L"Arrival settles and releases its frame-clock subscription",
           window.shownOpacity == 1 && rightTargets() > 0 && !FrameClock::Instance().Running(&window));
    record(L"Fluid availability follows the executable major version", fluid == update::FluidAvailable());
    window.Choose(window.SectionIndex(L"시작과 검색"));
    CheckPageTransition(record, capture, rightTargets);
    record(L"The new page becomes interactive and then stops drawing", rightTargets() > 0 && !FrameClock::Instance().Running(&window));
    CheckSearchTransition(fixture, record, window, fluid, capture);
    record(L"Dismissal retires input, paint resources and the frame clock", !window.surface.Visible() &&
           window.paintCache.LayoutCount() == 0 && window.paintCache.BrushCount() == 0 && !FrameClock::Instance().Running(&window));
    fixture.Set("Animations", Json::Of(false));
    record(L"Disabled motion fixture saved", data::Save(L"settings.json", fixture));
    window.Open();
    Advance(60);
    record(L"Disabled animations show the settled page immediately", window.view.arrival >= 1.1 && window.shownOpacity == 1 &&
           rightTargets() > 0 && !FrameClock::Instance().Running(&window));
    CheckMotionSpeed(fixture, passed, frames, record, window, fluid, capture);
}

bool SettingsWindow::CheckMotion() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("LightEffects", Json::Of(false));
    fixture.Set("UIVersion", Json::Of(100.0));
    fixture.Set("UITheme", Json::Of(1.0));
    bool passed = data::Save(L"settings.json", fixture);
    Json checks = Json::Array(), frames = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(ok));
        checks.Push(std::move(check));
        passed = passed && ok;
    };
    {
        CheckSettledTargets(fixture, passed, frames, record);
    }
    return RestoreMotionFixture(original, passed, checks, frames, record);
}
}  // namespace otb
