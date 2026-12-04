#include "dock/Dock.h"
#include "dock/DexLayout.h"
#include "dock/TopBar.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include <cmath>
#include <filesystem>
#include <fstream>

namespace otb {
bool Dock::CheckDex() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("DexDesktop", Json::Of(true));
    fixture.Set("DockSizePercent", Json::Of(100.0));
    fixture.Set("DockAutoHide", Json::Of(false));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto closeTo = [](float a, float b) { return std::abs(a - b) < .1f; };
    record(L"1920px reference: Finder at 796, grid at 947, first app at 987", closeTo(dex::GroupLeft(1920, 4, false), 796) &&
        closeTo(dex::GroupLeft(1920, 4, false) + dex::GridLeft + 17, 947) &&
        closeTo(dex::GroupLeft(1920, 4, false) + dex::AppsStart + dex::Pitch / 2, 987));
    record(L"Running group adds only one 20 DIP gap", closeTo(dex::GroupLeft(1920, 5, true), 767));
    float bandHeight = style::Version() == 95 ? 26.f : 36.f;
    float panelTop = style::Version() == 95 ? 34.f : 42.f;
    record(L"Topbar and panel reference geometry", closeTo(TopBar::Height(), bandHeight) && closeTo(TopBar::PanelTop(), panelTop));
    HWND active = GetForegroundWindow();
    RECT workBefore{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workBefore, 0);
    {
        Dock dock(false);
        // Populate only the fixture, without launching apps or persisting pins.
        dock.items.clear();
        for (int i = 0; i < 4; ++i) {
            Pin pin;
            pin.key = L"dex-fixture-" + std::to_wstring(i);
            pin.name = L"Reference app";
            pin.target = L"C:\\Windows\\explorer.exe";
            dock.items.push_back(Item{pin, {}, true});
        }
        dock.Layout();
        dock.DrawApps();
        RECT bounds{};
        GetWindowRect(dock.apps.Handle(), &bounds);
        float scale = dock.apps.Scale();
        record(L"Actual full-width dock stays 42 DIP high", closeTo(float(bounds.bottom - bounds.top) / scale, 42));
        record(L"Pinned-only group has no phantom gap", closeTo(dock.groupGap, 0) && closeTo(dock.ItemX(1) - dock.ItemX(0), 38));
        record(L"Finder and app grid have distinct hit areas", dock.HitDex(dock.dexLeft + 60) == kSearchSlot &&
            dock.HitDex(dock.dexLeft + dex::GridLeft + 17) == kDexAppsSlot && dock.HitDex(dock.ItemX(0) + 19) == -1);
        float back = dock.appsWidth - dex::NavEnd - dex::NavKey / 2;
        record(L"Three separate navigation targets", dock.HitDex(back) == kDexBackSlot &&
            dock.HitDex(back - dex::NavKey) == kDexShowSlot && dock.HitDex(back - 2 * dex::NavKey) == kDesktopsSlot);
        dock.items.back().pinned = false;
        dock.Layout();
        record(L"Running group hit geometry includes the separator", closeTo(dock.groupGap, 20) && closeTo(dock.ItemX(3) - dock.ItemX(2), 58));
        dock.DrawApps();
        TopBar top(false);
        top.ProbeMedia();
        RECT band{};
        GetWindowRect(top.LeftWindow(), &band);
        record(L"Actual topbar uses the selected reference band height", closeTo(float(band.bottom - band.top) / scale, bandHeight));
        // Let the compositor present owned surfaces; send no input to the desktop.
        ULONGLONG end = GetTickCount64() + 180;
        while (GetTickCount64() < end) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
            Sleep(6);
        }
        record(L"Dock capture saved", SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dex-dock.png"));
        record(L"Clock capture saved", SaveProbeWindow(top.LeftWindow(), DataFolder() + L"\\dex-clock.png"));
        top.CloseMedia();
    }
    RECT workAfter{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workAfter, 0);
    record(L"Probe leaves foreground and work area unchanged", GetForegroundWindow() == active && EqualRect(&workBefore, &workAfter));
    record(L"Copied preferences restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Reference dimensions, actual owned DeX surfaces and hit areas; no app launch or global keyboard/mouse input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dex.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
