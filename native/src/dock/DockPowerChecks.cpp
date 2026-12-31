#include "dock/Dock.h"
#include "custom/Power.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include "gfx/ProbeScreen.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void PumpPower(DWORD milliseconds) {
    const auto until = GetTickCount64() + milliseconds;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(5);
    } while (GetTickCount64() < until);
}
}

void Dock::CheckPowerClock(auto& fixture, auto& record, auto& dock, auto& broadcast, auto& capture, auto& colourful) {
    for (bool language : {false, true}) {
        fixture.Set("DockInputLanguage", Json::Of(language));
        data::Save(L"settings.json", fixture);
        dock.ReadSettings();
        dock.Layout();
        dock.statusPress[kPower].scale.value = 1.08f;
        for (double seconds : {.12, 1.1, 3.55, 3.84}) {
            dock.charging = seconds;
            ChargeAt(seconds, dock.charge);
            const float right = dock.powerX + dock.powerWidth / 2 + 26;
            auto pose = ChargeWithin(dock.charge, D2D1::RectF(right - 52, 10.5f, right, 33.5f), D2D1::RectF(5, 4, dock.statusWidth - 5, 40));
            record(L"Charge outline fits the real status host, including the narrow language-off layout", right - pose.expandedWidth >= 4.99f && pose.expandedHeight <= 36);
            const std::wstring name = (language ? L"language-" : L"plain-") + std::to_wstring(int(seconds * 1000));
            record(L"Actual charging pose captured", capture(name.c_str()));
            if (seconds == 1.1)
                record(L"Resting colour off still presents a colourful connection celebration", colourful());
            if (seconds == 1.1)
                record(L"Expanded battery takes taps over the icons it covers", dock.HitStatus(int((right - pose.expandedWidth + 10) * dock.status.Scale())) == kPower);
        }
    }
    dock.charging = -1;
    dock.statusPress[kPower].scale.value = 1;
    record(L"Neutral resting capsule restored and captured", capture(L"neutral-rest") && !colourful());
    dock.coloredCharging = true;
    record(L"Optional coloured resting capsule still works", capture(L"coloured-rest") && colourful());
    dock.PlayCharge();
    PumpPower(150);
    const auto elapsed = dock.charging;
    broadcast();
    record(L"Repeated connected messages do not restart charge motion", dock.charging == elapsed);
}

bool Dock::SamplePowerPixel(auto& dock) {
    RECT window{};
    GetWindowRect(dock.status.Handle(), &window);
    const float scale = dock.status.Scale();
    const float right = dock.powerX + dock.powerWidth / 2 + 26;
    const auto at = D2D1::RectF(right - 52, 10.5f, right, 33.5f);
    const auto pose = ChargeWithin(dock.charge, at, D2D1::RectF(5, 4, dock.statusWidth - 5, 40));
    const float left = dock.charging >= 0 ? right - (52 + (pose.expandedWidth - 52) * pose.morph) : right - 52;
    HDC screen = probe_screen::Read();
    int count = 0;
    for (float x = left + 10; x < right - 10; x += 2) {
        COLORREF pixel = GetPixel(screen, window.left + int(x * scale), window.top + int(22 * scale));
        const int hi = std::max({GetRValue(pixel), GetGValue(pixel), GetBValue(pixel)});
        const int lo = std::min({GetRValue(pixel), GetGValue(pixel), GetBValue(pixel)});
        count += pixel != CLR_INVALID && hi - lo > 55;
    }
    ReleaseDC(nullptr, screen);
    return count >= 3;
}

void Dock::CheckDisconnectState(auto& record, bool& plugged, auto& dock, auto& broadcast) {
    plugged = false;
    broadcast();
    record(L"Unplug immediately retires expansion and its frame clock", dock.charging < 0 && !FrameClock::Instance().Running(&dock.charge));
    dock.chargeAnimation = false;
    plugged = true;
    broadcast();
    record(L"Disabled charge animation still updates connected state", dock.connectedBefore == 1 && dock.charging < 0);
    dock.chargeAnimation = true;
    dock.PlayCharge();
    dock.status.Hide();
    PumpPower(100);
    record(L"Hidden status retires active charging work", dock.charging < 0 && !FrameClock::Instance().Running(&dock.charge));
}

bool Dock::CheckPowerChanges(auto& original, auto& fixture, bool& passed, auto& checks, auto& record) {
    style::Reload();
    {
        bool plugged = false;
        Dock dock(false, nullptr, false, true, [&](bool& external) { external = plugged; return 67; });
        PumpPower(150);
        auto broadcast = [&] { SendMessageW(dock.status.Handle(), WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0); };
        auto capture = [&](const wchar_t* name) {
            dock.DrawStatus();
            PumpPower(60);
            return SaveProbeWindow(dock.status.Handle(), DataFolder() + L"\\dock-power-" + name + L".png");
        };
        auto colourful = [&] {
            return SamplePowerPixel(dock);
        };
        record(L"Initial disconnected state does not animate", dock.connectedBefore == 0 && dock.charging < 0);
        plugged = true;
        broadcast();
        record(L"Actual dock power message starts a finite charging clock", dock.connectedBefore == 1 && dock.charging == 0 && FrameClock::Instance().Running(&dock.charge));
        FrameClock::Instance().Stop(&dock.charge);
        CheckPowerClock(fixture, record, dock, broadcast, capture, colourful);
        CheckDisconnectState(record, plugged, dock, broadcast);
    }
    record(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual dock status frames and own-window power broadcasts with injected battery readings; no charger, live setting or global input changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dock-power.json", std::ios::binary) << report.Serialize();
    return passed;
}

bool Dock::CheckPower() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    for (const auto* key : {"DexDesktop", "TopStatusBar", "DuoStatusIcon", "ChargeSoundEnabled", "DockChargingColor", "DockInputLanguage"})
        fixture.Set(key, Json::Of(false));
    fixture.Set("DockEdge", Json::Of(3.0));
    fixture.Set("DockStatusItems", Json::Array());
    fixture.Set("ChargeAnimation", Json::Of(true));
    bool passed = data::Save(L"settings.json", fixture);
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = ok && passed;
    };
    record(L"Five-second windows weight elapsed time, ignore duplicate frames and reset on source change", custom::CheckPowerWindow());
    return CheckPowerChanges(original, fixture, passed, checks, record);
}
}  // namespace otb
