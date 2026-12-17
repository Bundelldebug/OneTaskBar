#include "launcher/DetailPanel.h"

#include <filesystem>
#include <shellscalingapi.h>
#include <fstream>
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "island/Island.h"
#include "launcher/ActivityOrigin.h"
#include "launcher/NowBar.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
void DetailPanel::CheckOutputSource(auto& check, auto& pump, auto& detail, auto& source, RECT& origin,
    RECT& panel) {
    data::SetPreference("Animations", false);
    style::Reload();
    detail.OpenOutput(source.OutputOrigin());
    check(L"Disabled animation still holds source for the open panel", detail.Visible() && source.outputOrigin->Active());
    detail.OpenPage(L"sound");
    check(L"Ordinary page opening clears transient activity placement", !detail.FromActivity() && !source.outputOrigin->Active());
    detail.HideNow();
    {
        DetailPanel temporary;
        temporary.OpenOutput(source.OutputOrigin());
    }
    check(L"Retiring destination releases source without a close animation", !source.outputOrigin->Active());
    data::SetPreference("Animations", true);
    style::Reload();

    Island island;
    island.ProbeMedia(MediaCard::Sample(), true);
    island.SetExpanded(true);
    pump(850);
    const auto savedOutput = Island::openOutput;
    Island::openOutput = [&](const Bud& bud) { origin = bud.source; detail.OpenOutput(bud); };
    bool islandPressed = false;
    for (const auto& spot : island.spots) {
        if (spot.id != Island::kOutput) continue;
        island.Press((spot.rect.left + spot.rect.right) / 2, (spot.rect.top + spot.rect.bottom) / 2);
        islandPressed = true;
        break;
    }
    pump(750);
    GetWindowRect(detail.Handle(), &panel);
    check(L"Island output key opens beside its own top origin", islandPressed && detail.FromActivity() && panel.top >= origin.top && panel.top - origin.top < 30 * detail.surface.Scale());
    SaveProbeWindow(detail.Handle(), DataFolder() + L"\\island-output-panel.png");
    detail.Close();
    pump(700);
    check(L"Island source returns after output close", island.Expanded() && !island.outputOrigin->Active());
    Island::openOutput = savedOutput;
}

bool DetailPanel::CheckStaleLease(bool& passed, auto& checks, auto& check, auto& original) {
    int releases = 0, changes = 0;
    Bud stale;
    {
        ActivityOrigin source([&](float value) { if (value < 0) ++releases; else ++changes; });
        const auto first = source.From(RECT{0, 0, 100, 40});
        stale = source.From(RECT{100, 0, 200, 40});
        first.release();
        check(L"Older lease cannot release the newer owner", source.Active() && releases == 0);
        stale.take(1);
        stale.release();
        stale.release();
        check(L"Lease releases once", changes == 1 && releases == 1 && !source.Active());
        stale = source.From(RECT{0, 0, 100, 40});
    }
    stale.take(1);
    stale.release();
    check(L"Retired source invalidates popup callbacks", changes == 1 && releases == 1);
    LauncherPanel::KeepOnDeactivate(false);
    data::Save(L"settings.json", original);
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned player/panel actions, real read-only output enumeration; no volume/output/playback/registration changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"activity-output-checks.json") << report.Serialize();
    return passed;
}

void DetailPanel::SetOutputFixture(auto& original) {
    data::Load(L"settings.json", original);
    auto fixture = original;
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("DockEdge", Json::Of(3.0));
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("SquircleIsland", Json::Of(true));
    fixture.Set("ShowNowBar", Json::Of(true));
    data::Save(L"settings.json", fixture);
    style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
}

void DetailPanel::CheckBottomOutput(auto& check, auto& pump, auto& detail, int& quickBack, auto& source,
    RECT& origin, RECT& panel) {
    GetWindowRect(detail.Handle(), &panel);
    Log("activity-bounds", "source " + std::to_string(origin.top) + ".." + std::to_string(origin.bottom) +
        ", panel " + std::to_string(panel.top) + ".." + std::to_string(panel.bottom) + ", scale " + std::to_string(detail.surface.Scale()));
    check(L"Bottom output chooser keeps source bottom instead of Quick corner", std::abs(panel.bottom - origin.bottom) <= 2);
    check(L"Output chooser remains centred over source", std::abs((panel.left + panel.right) / 2 - (origin.left + origin.right) / 2) <= 2);
    check(L"Output chooser uses source monitor", MonitorFromWindow(detail.Handle(), MONITOR_DEFAULTTONEAREST) == MonitorFromRect(&origin, MONITOR_DEFAULTTONEAREST));
    check(L"Source stays expanded for return", source.Expanded() && source.outputOrigin->Active());
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    check(L"Taken player has no remaining hit region", GetWindowRgn(source.Handle(), region) == NULLREGION);
    DeleteObject(region);
    SaveProbeWindow(detail.Handle(), DataFolder() + L"\\activity-output-panel.png");
    auto sameBounds = [&] {
        RECT current{};
        return GetWindowRect(detail.Handle(), &current) && EqualRect(&panel, &current);
    };
    detail.Pressed(kAppVolumes);
    pump(450);
    check(L"App volume retains output window position and dimensions", detail.appsPage && sameBounds());
    detail.Pressed(kBack);
    pump(450);
    check(L"Output returns in the original window", !detail.appsPage && sameBounds());
    detail.Pressed(kBack);
    pump(700);
    check(L"Output back returns to player without Quick panel", !detail.Visible() && !source.outputOrigin->Active() && source.Expanded() && quickBack == 0);
    source.Paint();
    region = CreateRectRgn(0, 0, 0, 0);
    check(L"Returning player restores hit geometry", GetWindowRgn(source.Handle(), region) != NULLREGION);
    DeleteObject(region);
    detail.OpenOutput(source.OutputOrigin());
    pump(80);
    detail.HideNow();
    check(L"Interrupted opening releases source immediately", !source.outputOrigin->Active());
}

void DetailPanel::CheckOwnOutput(auto& check, auto& pump) {
    {
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(style::DockMonitor(), &screen);
        UINT dpiX = 96, dpiY = 96;
        GetDpiForMonitor(style::DockMonitor(), MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        const float height = (screen.rcMonitor.bottom - screen.rcMonitor.top) / (dpiY / 96.f);
        DetailPanel detail;
        int quickBack = 0;
        detail.back = [&] { ++quickBack; };
        NowBar source([] { return 900.f; }, [=] { return height - 56; });
        source.ProbeShow(true);
        pump(850);
        RECT origin{};
        source.openOutput = [&](const Bud& bud) { origin = bud.source; detail.OpenOutput(bud); };
        bool pressed = false;
        for (const auto& spot : source.spots) {
            if (spot.id != NowBar::kOutput) continue;
            const auto at = MAKELPARAM(int((spot.rect.left + spot.rect.right) / 2 * source.surface->Scale()), int((spot.rect.top + spot.rect.bottom) / 2 * source.surface->Scale()));
            SendMessageW(source.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessageW(source.Handle(), WM_LBUTTONUP, 0, at);
            pressed = true;
            break;
        }
        pump(140);
        check(L"Own output key routes its actual source rectangle", pressed && !IsRectEmpty(&origin) && detail.FromActivity());
        SaveProbeScreen(DataFolder() + L"\\activity-output-opening.png");
        pump(700);
        RECT panel{};
        CheckBottomOutput(check, pump, detail, quickBack, source, origin, panel);
        CheckOutputSource(check, pump, detail, source, origin, panel);
    }
}

bool DetailPanel::CheckActivityOutput() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto pump = [](DWORD duration) {
        const auto end = GetTickCount64() + duration;
        do {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
            Sleep(4);
        } while (GetTickCount64() < end);
    };
    Json original;
    SetOutputFixture(original);
    CheckOwnOutput(check, pump);
    return CheckStaleLease(passed, checks, check, original);
}
}  // namespace otb
