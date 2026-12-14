#include "dock/TopBar.h"
#include "gfx/FrameClock.h"
#include "shell/Pins.h"
#include "shell/DataStore.h"
#include "core/Log.h"
#include "core/Json.h"
#include "ui/Style.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void Advance(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(6);
    }
}
int OwnWindows() {
    int count = 0;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (process == GetCurrentProcessId())
            ++*reinterpret_cast<int*>(data);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&count));
    return count;
}
}

void TopBar::CheckRestoredBattery(auto& fixture, auto& record, auto& animationKey, bool& external, int& level, auto& bar,
    auto& power) {
    record(L"Restoring the bar does not replay a hidden connection", bar.right->Visible() && bar.batteryConnected && bar.charging < 0);
    fixture.Set("ChargeAnimation", Json::Of(false));
    record(L"Disabled charge fixture saved", data::Save(L"settings.json", fixture));
    style::Reload();
    bar.Refresh();
    external = false;
    power();
    external = true;
    power();
    record(L"Disabled charging animation still updates the bolt immediately", bar.batteryConnected && bar.charging < 0);
    fixture.Set("ChargeAnimation", Json::Of(true));
    fixture.Set("Animations", Json::Of(false));
    record(L"Disabled motion fixture saved", data::Save(L"settings.json", fixture));
    style::Reload();
    bar.Refresh();
    external = false;
    power();
    external = true;
    power();
    record(L"Disabled animations update power without a frame subscription", bar.batteryConnected && bar.charging < 0 &&
           !FrameClock::Instance().Running(animationKey));
    level = -1;
    power();
    record(L"Unknown or missing battery retires charge state", bar.batteryLevel == -1 && !bar.batteryConnected && bar.charging < 0);
    fixture.Set("Animations", Json::Of(true));
    record(L"Motion fixture restored", data::Save(L"settings.json", fixture));
    style::Reload();
    bar.Refresh();
    level = 70;
    power();
    record(L"First known plugged-in state does not create a false connection animation", bar.batteryConnected && bar.charging < 0);
    external = false;
    power();
    external = true;
    SendMessageW(bar.right->Handle(), WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    record(L"Resume refreshes power immediately", bar.batteryConnected && bar.charging >= 0);
}

void TopBar::SavePowerFrame(bool& passed, auto& frames, auto& bar, auto& bounds, const wchar_t*& name) {
    bool saved = SaveProbeWindow(bar.right->Handle(), DataFolder() + L"\\" + name + L".png");
    Json frame = Json::Object();
    frame.Set("name", Json::Of(std::wstring(name)));
    frame.Set("elapsed", Json::Of(bar.charging));
    frame.Set("morph", Json::Of(double(bar.charge.morph)));
    frame.Set("sameBounds", Json::Of(bounds()));
    frame.Set("saved", Json::Of(saved));
    frames.Push(std::move(frame));
    passed = saved && passed;
}

bool TopBar::FinishTopPowerReport(bool& passed, auto& checks, auto& frames, double& eventMilliseconds) {
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("broadcastHandlerMilliseconds", Json::Of(eventMilliseconds));
    report.Set("checks", std::move(checks));
    report.Set("frames", std::move(frames));
    report.Set("scope", Json::Of(std::wstring(L"Actual topbar windows, own WM_POWERBROADCAST, real clock fallback, injected read-only power state; no physical charger or OS power-setting change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"topbar-power.json", std::ios::binary) << report.Serialize();
    return passed;
}

void TopBar::CheckExternalPower(auto& record, auto& bar, int& windows, auto& bounds, auto& power, auto& capture) {
    Advance(320);
    capture(L"topbar-power-expanded");
    record(L"Expanded charge stays in the same topbar host", bar.charge.morph > .9f && bounds() && OwnWindows() == windows);
    double elapsed = bar.charging;
    power();
    record(L"Repeated power broadcasts do not restart the animation", bar.charging == elapsed);
    Advance(500);
    capture(L"topbar-power-color");
    SendMessageW(bar.right->Handle(), WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    Advance(80);
    capture(L"topbar-power-suspend");
}

void TopBar::PreparePowerFixture(auto& fixture) {
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("ChargeAnimation", Json::Of(true));
    fixture.Set("DexDesktop", Json::Of(true));
    fixture.Set("TopStatusBar", Json::Of(true));
    fixture.Set("ShowNowBar", Json::Of(false));
}

void TopBar::MeasurePowerAnimation(double& eventMilliseconds, auto& power) {
    LARGE_INTEGER frequency, begin, end;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&begin);
    power();
    QueryPerformanceCounter(&end);
    eventMilliseconds = double(end.QuadPart - begin.QuadPart) * 1000 / frequency.QuadPart;
}

void TopBar::CheckPowerBar(auto& animationKey, auto& bar) {
    bar.probe = true;
    bar.media = MediaSession::State{};
    bar.Layout();
    animationKey = &bar.charge;
    Advance(120);
}

void TopBar::CheckUnplugAnimation(bool& external, auto& power, auto& capture) {
    Advance(80);
    capture(L"topbar-power-unplugged");
    external = true;
    power();
    Advance(4200);
    capture(L"topbar-power-complete");
}

void TopBar::CheckRealClock(auto& record, bool& external, auto& bar, auto& power) {
    external = false;
    power();
    external = true;
    Advance(1250);  // no power packet: exercise the existing real one-second clock timer
    record(L"The real clock timer recovers a missing broadcast within one cycle", bar.batteryConnected && bar.charging >= 0);
    bar.Conceal(true);
}

void TopBar::CheckConcealedPower(auto& record, bool& external, auto& bar, int& windows, auto& power) {
    external = false;
    power();
    external = true;
    power();
    record(L"A concealed bar stays hidden when charging starts", !bar.right->Visible() && bar.charging < 0 && OwnWindows() == windows);
    bar.Conceal(false);
}

void TopBar::ExerciseTopPower(auto& fixture, bool& passed, auto& frames, auto& record, auto& animationKey,
    double& eventMilliseconds) {
    bool external = false;
    int level = 70;
    TopBar bar(false, [&](bool& connected) { connected = external; return level; });
    CheckPowerBar(animationKey, bar);
    RECT normal{};
    GetWindowRect(bar.right->Handle(), &normal);
    int windows = OwnWindows();
    auto bounds = [&] {
        RECT now{};
        return GetWindowRect(bar.right->Handle(), &now) && EqualRect(&normal, &now);
    };
    auto power = [&] { SendMessageW(bar.right->Handle(), WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0); };
    auto capture = [&](const wchar_t* name) {
        SavePowerFrame(passed, frames, bar, bounds, name);
    };
    record(L"Initial battery state does not animate", bar.batteryLevel == 70 && !bar.batteryConnected && bar.charging < 0);
    capture(L"topbar-power-before");
    external = true;
    MeasurePowerAnimation(eventMilliseconds, power);
    record(L"Power broadcast immediately updates the visible state and starts motion", bar.batteryConnected && bar.charging == 0 &&
           FrameClock::Instance().Running(animationKey) && eventMilliseconds < 500);
    CheckExternalPower(record, bar, windows, bounds, power, capture);
    record(L"Suspend restores the normal frame and retires charge work", bar.charging < 0 && !FrameClock::Instance().Running(animationKey));
    SendMessageW(bar.right->Handle(), WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    record(L"Resume on the same power source does not replay the animation", bar.charging < 0 && bar.batteryConnected);
    external = false;
    power();
    record(L"Unplug immediately restores siblings and stops the charge clock", !bar.batteryConnected && bar.charging < 0 &&
           !FrameClock::Instance().Running(animationKey));
    CheckUnplugAnimation(external, power, capture);
    record(L"Completed motion releases its frame subscription without moving the host", bar.charging < 0 &&
           !FrameClock::Instance().Running(animationKey) && bounds());
    CheckRealClock(record, external, bar, power);
    record(L"Hiding the bar retires active motion", !bar.right->Visible() && bar.charging < 0 && !FrameClock::Instance().Running(animationKey));
    CheckConcealedPower(record, external, bar, windows, power);
    CheckRestoredBattery(fixture, record, animationKey, external, level, bar, power);
}

bool TopBar::CheckPower() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    PreparePowerFixture(fixture);
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array(), frames = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json check = Json::Object();
        check.Set("name", Json::Of(std::wstring(name)));
        check.Set("passed", Json::Of(ok));
        checks.Push(std::move(check));
        passed = ok && passed;
    };
    int initialWindows = OwnWindows();
    const void* animationKey = nullptr;
    double eventMilliseconds = 0;
    {
        ExerciseTopPower(fixture, passed, frames, record, animationKey, eventMilliseconds);
    }
    record(L"Owner retirement releases the animation and all topbar windows", !FrameClock::Instance().Running(animationKey) && OwnWindows() == initialWindows);
    record(L"Isolated original settings restored", data::Save(L"settings.json", original) &&
           Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize());
    return FinishTopPowerReport(passed, checks, frames, eventMilliseconds);
}
}  // namespace otb
