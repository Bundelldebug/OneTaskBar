#include "dock/DockDisplays.h"

#include <filesystem>
#include <fstream>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "launcher/LiveActivityLayout.h"
#include "PanelProbe.h"
#include "settings/SettingsModel.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
namespace {
void PumpAlignment(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
}  // namespace
bool DockDisplays::CheckAlignment() {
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
    Json original;
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("DockAlignLeft", Json::Of(true));
    fixture.Set("DockEdge", Json::Of(3.0));
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("ShowNowBar", Json::Of(true));
    fixture.Set("NowBarStyle", Json::Of(0.0));
    check(L"Copied left-alignment settings saved", data::Save(L"settings.json", fixture));
    style::Reload();
    {
        Dock dock(false);
        // This capacity scene supplies48 synthetic apps. Real shell events must not replace them while its row settles.
        DeregisterShellHookWindow(dock.apps.Handle());
        MSG pending{};
        while (PeekMessageW(&pending, dock.apps.Handle(), dock.shellHook, dock.shellHook, PM_REMOVE)) {}
        while (PeekMessageW(&pending, dock.apps.Handle(), WM_APP + 41, WM_APP + 41, PM_REMOVE)) {}
        NowBar bar([&] { return dock.StartX(); }, [&] { return dock.Top(); });
        ActivityChips chips([&] {
            const auto line = bar.DockLine();
            return ActivityChips::Place{line.shown, line.media, line.right, line.bottom, line.top, line.gap};
        }, [&] { return dock.Monitor(); });
        bar.reserve = [&](float gap, bool media) { return chips.Reserved(gap, media); };
        bar.spaceChanged = [&](float length) { dock.SetMediaSpace(length); };
        bar.placed = [&] { chips.Refresh(); };
        activity::Probe(true);
        bar.ProbeShow(false);
        PumpAlignment(1000);
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(dock.Monitor(), &info);
        const float scale = dock.apps.Scale(), width = (info.rcMonitor.right - info.rcMonitor.left) / scale;
        RECT app{}, start{};
        GetWindowRect(dock.apps.Handle(), &app);
        GetWindowRect(dock.start.Handle(), &start);
        auto folded = bar.Fit(false);
        const auto line = bar.DockLine();
        check(L"Start piece is at the far left", std::abs((start.left - info.rcMonitor.left) / scale - 12) < 1);
        check(L"Apps pill follows the far-left start piece", std::abs((app.left - info.rcMonitor.left) / scale - 64) < 1);
        auto filledCapacity = [&](float left, bool verify) {
            const auto originalItems = dock.all;
            const auto sample = dock.all.empty() ? Dock::Item{} : dock.all.front();
            dock.all.resize(48, sample);
            dock.Layout();
            PumpAlignment(850);
            RECT filled{};
            GetWindowRect(dock.apps.Handle(), &filled);
            const float right = (filled.right - info.rcMonitor.left) / scale;
            const float boundary = std::min(left, width - dock.statusWidth - 12);
            if (verify) {
                check(L"Capacity workload retains all48 synthetic entries", dock.all.size() == 48);
                check(L"Full apps row keeps the real twelve-DIP activity gap", !dock.hidden.empty() && right <= boundary - 11);
                check(L"Another icon would cross the real activity gap", right + kAppPitch > boundary - 12);
            }
            const auto capacity = dock.items.size() + (dock.hidden.empty() ? 0 : 1);
            dock.all = originalItems;
            dock.Layout();
            return capacity;
        };
        const float reserved = chips.Reserved(line.gap, true);
        check(L"Media reserves only its actual group width", std::abs(dock.mediaSpace - folded.w - reserved) < 1);
        check(L"Media and activity group remain centred", std::abs(folded.x + (folded.w + reserved) / 2 - width / 2) < 1);
        check(L"Left dock remains clear of central activity zone", (app.right - info.rcMonitor.left) / scale <= (width - dock.mediaSpace) / 2 - 11);
        check(L"Centre media scene captured", SaveProbeWindow(bar.Handle(), DataFolder() + L"\\alignment-media.png"));
        check(L"Left apps scene captured", SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\alignment-apps.png"));
        filledCapacity(folded.x, true);
        bar.media.active = false;
        bar.Refresh();
        PumpAlignment(800);
        check(L"Activities without media retain central placement", !chips.chips.empty() && std::abs((chips.chips.front().x + chips.chips.back().x + chips.chips.back().w) / 2 - width / 2) < 1);
        if (!chips.chips.empty()) {
            const float chipWidth = chips.chips.back().x + chips.chips.back().w - chips.chips.front().x;
            check(L"Activities alone reserve no extra trailing chip gap", std::abs(dock.mediaSpace - chipWidth) < 1);
            filledCapacity(chips.chips.front().x, true);
        }
        activity::Probe(false);
        for (int choice : {0, 1}) {
            data::SetPreferenceNumber("NowBarStyle", choice);
            style::Reload();
            bar.ProbeShow(false);
            PumpAlignment(800);
            const auto mediaOnly = bar.Fit(false);
            check(L"Media alone reserves its actual compact width in both styles", std::abs(dock.mediaSpace - mediaOnly.w) < 1);
            const auto actualCapacity = filledCapacity(mediaOnly.x, true);
            const float actualSpace = dock.mediaSpace;
            dock.SetMediaSpace(live_layout::CentreRoom(width));
            const auto conservativeCapacity = filledCapacity((width - dock.mediaSpace) / 2, false);
            dock.SetMediaSpace(actualSpace);
            check(L"Real capsule width releases additional visible app slots", actualCapacity > conservativeCapacity);
        }
        bar.media.active = false;
        bar.Refresh();
        check(L"No live activity releases central reserved room", dock.mediaSpace == 0);
        for (int edge : {0, 1, 2}) {
            data::SetPreferenceNumber("DockEdge", edge);
            style::Reload();
            check(L"Side and top positions retain their own alignment", !style::DockBottomLeft());
        }
        data::SetPreferenceNumber("DockEdge", 3);
        data::SetPreference("DexDesktop", true);
        style::Reload();
        check(L"Dex retains reference full-width dock", !style::DockBottomLeft());
        bar.placed = nullptr;
        bar.reserve = nullptr;
        bar.spaceChanged = nullptr;
    }
    activity::Shutdown();
    settings::Prefs prefs;
    prefs.Load();
    settings::Host host;
    auto sections = settings::BuildSections({&prefs, &host, [](const auto&) {}, [] {}, nullptr});
    bool callback = false;
    for (auto& section : sections) for (auto& block : section.blocks) {
        if (block.title != L"하단 작업표시줄 정렬") continue;
        block.set(0);
        callback = !prefs.Flag("DockAlignLeft", true);
        block.set(1);
        callback = callback && prefs.Flag("DockAlignLeft", false);
    }
    check(L"Actual alignment control saves both choices", callback);
    for (float width : {800.f, 1280.f, 2560.f}) {
        const auto room = live_layout::CentreRoom(width);
        check(L"Central reservation leaves app room on narrow and wide screens", (width - room) / 2 >= 200 && room <= 552);
    }
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Actual owned dock/media/activity layout and settings callbacks; synthetic width limits; no appbar or global input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dock-alignment.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
