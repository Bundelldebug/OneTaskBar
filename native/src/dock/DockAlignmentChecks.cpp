#include "dock/DockDisplays.h"

#include <filesystem>
#include <fstream>

#include "core/Log.h"
#include "core/RustFeatures.h"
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
auto DockDisplays::CheckDockGeometry(auto& capacityScenes, auto& check, auto& dock, auto& bar, auto& chips,
    MONITORINFO& info, const float& scale, const float& width, float& left, bool& verify) {
    const auto originalItems = dock.all;
    const auto sample = dock.all.empty() ? Dock::Item{} : dock.all.front();
    dock.all.resize(48, sample);
    dock.Layout();
    if (verify) bar.Reload();
    PumpAlignment(850);
    RECT filled{};
    GetWindowRect(dock.apps.Handle(), &filled);
    const float right = (filled.right - info.rcMonitor.left) / scale;
    float rowLeft = chips.chips.empty() ? left : chips.chips.front().x;
    if (bar.shown) rowLeft = chips.chips.empty() ? bar.Fit(false).x : std::min(bar.Fit(false).x, rowLeft);
    const float boundary = std::min(rowLeft, width - dock.statusWidth - 12);
    Json geometry = Json::Object();
    geometry.Set("verified", Json::Of(verify));
    geometry.Set("mediaShown", Json::Of(bar.shown));
    geometry.Set("mediaStyle", Json::Of(double(style::Glass95() && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["NowBarStyle"].Number(0))));
    geometry.Set("mediaSpace", Json::Of(double(dock.mediaSpace)));
    geometry.Set("appsRight", Json::Of(double(right)));
    geometry.Set("activityLeft", Json::Of(double(rowLeft)));
    geometry.Set("boundary", Json::Of(double(boundary)));
    geometry.Set("hiddenApps", Json::Of(double(dock.hidden.size())));
    geometry.Set("chips", Json::Of(double(chips.chips.size())));
    capacityScenes.Push(std::move(geometry));
    if (verify) {
        check(L"Capacity workload retains all48 synthetic entries", dock.all.size() == 48);
        check(L"Full apps row keeps the real twelve-DIP activity gap", !dock.hidden.empty() && right <= boundary - 11);
        check(L"Another icon would cross the real activity gap", right + kAppPitch > boundary - 12);
    }
    const auto capacity = dock.items.size() + (dock.hidden.empty() ? 0 : 1);
    dock.all = originalItems;
    dock.Layout();
    return capacity;
}

void DockDisplays::CheckAlignedMedia(auto& check, auto& dock, auto& bar, auto& chips, const float& width,
    auto& filledCapacity) {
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
        auto savedSpaceChanged = bar.spaceChanged;
        bar.spaceChanged = nullptr;
        dock.SetMediaSpace(live_layout::CentreRoom(width));
        const auto conservativeCapacity = filledCapacity((width - dock.mediaSpace) / 2, false);
        dock.SetMediaSpace(actualSpace);
        bar.spaceChanged = std::move(savedSpaceChanged);
        check(L"Real capsule width releases additional visible app slots", actualCapacity > conservativeCapacity);
    }
    bar.media.active = false;
    bar.heldMedia = {};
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
    bar.freeSpan = nullptr;
    bar.slot = nullptr;
    bar.round = nullptr;
    bar.moved = nullptr;
    chips.mediaMoved = nullptr;
}

bool DockDisplays::ApplyAlignmentSettings(bool& passed, auto& checks, auto& capacityScenes, auto& check, auto& original) {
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
    report.Set("capacityScenes", std::move(capacityScenes));
    report.Set("scope", Json::Of(std::wstring(L"Actual owned dock/media/activity layout and settings callbacks; synthetic width limits; no appbar or global input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dock-alignment.json", std::ios::binary) << report.Serialize();
    return passed;
}

void DockDisplays::PrepareAlignmentFixture(auto& check, auto& original) {
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("DockAlignLeft", Json::Of(true));
    fixture.Set("DockEdge", Json::Of(3.0));
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("ShowNowBar", Json::Of(true));
    fixture.Set("NowBarStyle", Json::Of(0.0));
    fixture.Set("NowBarStack", Json::Of(0.0));
    fixture.Set("NowBarRound", Json::Of(0.0));
    fixture.Set("NowBarOpen", Json::Of(0.0));
    fixture.Set("NowBarDummy", Json::Of(0.0));
    fixture.Set("NowBarDummyMedia", Json::Of(false));
    for (const auto* key : {"LiveCall", "LivePhone", "LiveSteam", "LiveClaude", "LiveAntigravity", "LiveChatGPT", "LiveGemini", "LiveTransfer", "LivePrivacy", "LiveQuiet", "LiveCharging", "LiveBuds"})
        fixture.Set(key, Json::Of(false));
    check(L"Copied left-alignment settings saved", data::Save(L"settings.json", fixture));
    style::Reload();
}

void DockDisplays::CheckChipPlacement(auto& dock, auto& bar, auto& chips) {
    bar.reserve = [&](float gap, float media) { return chips.Reserved(gap, media); };
    bar.spaceChanged = [&](float length) { dock.SetMediaSpace(length); };
    bar.placed = [&] { chips.Refresh(); };
    bar.freeSpan = [&](float& left, float& right) {
        left = dock.AppsRight();
        right = dock.StatusLeft();
        return dock.AppsLeft() && left >= 0 && right >= 0;
    };
    chips.mediaPresent = [&] { return bar.MediaWanted(); };
    bar.slot = [&] { return chips.MediaSlot(); };
    bar.round = [&] { return chips.MediaRound(); };
    chips.mediaMoved = [&] { bar.Replace(); };
    bar.moved = [&] { chips.Follow(); };
    activity::Probe(true);
    bar.ProbeShow(false);
    PumpAlignment(1000);
}

void DockDisplays::CountMediaSlots(auto& check, auto& dock, auto& bar, auto& chips, auto& folded,
    auto& filledCapacity) {
    check(L"Centre media scene captured", SaveProbeWindow(bar.Handle(), DataFolder() + L"\\alignment-media.png"));
    check(L"Left apps scene captured", SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\alignment-apps.png"));
    filledCapacity(folded.x, true);
    bar.media.active = false;
    bar.heldMedia = {};
    bar.Refresh();
    PumpAlignment(800);
    check(L"Activities without media start at the free span's left", !chips.chips.empty() && std::abs(chips.chips.front().x - bar.DockLine().roomLeft) < 1);
    if (!chips.chips.empty()) {
        const float chipWidth = chips.chips.back().x + chips.chips.back().w - chips.chips.front().x;
        check(L"Activities alone reserve no extra trailing chip gap", std::abs(dock.mediaSpace - chipWidth) < 1);
        filledCapacity(chips.chips.front().x, true);
    }
}

void DockDisplays::CheckStartAlignment(auto& capacityScenes, auto& check) {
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
            return ActivityChips::Place{line.shown, line.media, line.right, line.bottom, line.top, line.gap, line.origin, line.centre, line.middle, line.roomLeft, line.roomRight, line.mediaWidth};
        }, [&] { return dock.Monitor(); });
        CheckChipPlacement(dock, bar, chips);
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
            return CheckDockGeometry(capacityScenes, check, dock, bar, chips, info, scale, width, left, verify);
        };
        const float reserved = chips.Reserved(line.gap, line.mediaWidth);
        check(L"Media reserves only its actual group width", std::abs(dock.mediaSpace - folded.w - reserved) < 1);
        const float groupLeft = chips.chips.empty() ? folded.x : std::min(folded.x, chips.chips.front().x);
        const float groupRight = chips.chips.empty() ? folded.x + folded.w : std::max(folded.x + folded.w, chips.chips.back().x + chips.chips.back().w);
        check(L"Media and activity group start at the free span's left", std::abs(groupLeft - line.roomLeft) < 1 && groupRight <= line.roomRight + 1);
        check(L"Left dock remains clear of central activity zone", (app.right - info.rcMonitor.left) / scale <= (width - dock.mediaSpace) / 2 - 11);
        CountMediaSlots(check, dock, bar, chips, folded, filledCapacity);
        CheckAlignedMedia(check, dock, bar, chips, width, filledCapacity);

        // Apply the same fixture to this display and to an unrelated display key.
        MONITORINFOEXW screen{};
        screen.cbSize = sizeof(screen);
        GetMonitorInfoW(dock.Monitor(), &screen);
        const auto key = Narrow(rust::Take(otb_display_key(screen.szDevice, wcslen(screen.szDevice))));
        check(L"Display has a stable settings key", !key.empty());
        Json saved;
        data::Load(L"settings.json", saved);
        Json fixture = saved;
        fixture.Set("DockSearchButton", Json::Of(true));
        fixture.Set("DockDesktopsButton", Json::Of(false));
        fixture.Set("DockHideCovered", Json::Of(false));
        fixture.Set("DockClockMode", Json::Of(0.0));
        fixture.Set("DockCombine", Json::Of(0.0));
        fixture.Set("Seconds", Json::Of(true));
        fixture.Set("ShowDesktopButton", Json::Of(false));
        fixture.Set("DockEdgeGap", Json::Of(13.0));
        fixture.Set("DockStartGap", Json::Of(9.0));
        fixture.Set("Hover", Json::Of(true));
        fixture.Set("RunningDots", Json::Of(false));
        fixture.Set("NotificationBadge", Json::Of(true));
        fixture.Set("DockChargingColor", Json::Of(false));
        fixture.Set("DockMiddleClick", Json::Of(1.0));
        fixture.Set("DockWheelWindows", Json::Of(true));
        fixture.Set("DockWheelVolume", Json::Of(false));
        fixture.Set("StartIconWindows", Json::Of(false));
        Json& profiles = fixture.MutableMember("DockPerDisplay");
        profiles.Set(key, Json::Parse(R"({"DockSearchButton":2,"DockDesktopsButton":1,"DockHideCovered":1,"DockClockMode":3,"DockCombine":2,"Seconds":2,"ShowDesktopButton":1,"DockEdgeGap":1,"DockStartGap":11,"Hover":2,"RunningDots":1,"NotificationBadge":2,"DockChargingColor":1,"DockMiddleClick":3,"DockWheelWindows":2,"DockWheelVolume":1,"StartIconWindows":1})"));
        profiles.Set("other", Json::Parse(R"({"DockClockMode":2,"DockCombine":3})"));
        check(L"Display preferences saved to fixture", data::Save(L"settings.json", fixture));
        dock.ApplySettings();
        check(L"Only this output's app names, clock, buttons and hide policy are applied",
              dock.combine == 1 && dock.clockMode == 2 && !dock.searchButton && dock.desktopsButton && dock.hideCovered);
        check(L"Per-display seconds, desktop strip and both gaps",
              !dock.seconds && dock.desktopStrip && dock.edgeGap == 0 && dock.startGap == 40);
        check(L"This monitor can override hover, running dots, notification badge and charge color",
              !dock.hoverGrow && dock.runningDots && !dock.noticeBadge && dock.coloredCharging);
        check(L"Local mouse actions and Start logo",
              dock.middleClick == 2 && !dock.wheelWindows && dock.wheelVolume && dock.startLogo);
        profiles.Remove(key);
        check(L"Only this output reset", data::Save(L"settings.json", fixture));
        dock.ApplySettings();
        check(L"Reset follows global settings and ignores the other output",
              dock.combine == 0 && dock.clockMode == 0 && dock.searchButton && !dock.desktopsButton && !dock.hideCovered);
        check(L"Unspecified pixel gaps retain exact global values",
              dock.seconds && !dock.desktopStrip && dock.edgeGap == 13 && dock.startGap == 9);
        check(L"Reset restores global hover, running dots, notification badge and charge color",
              dock.hoverGrow && !dock.runningDots && dock.noticeBadge && !dock.coloredCharging);
        check(L"Reset restores global mouse actions and Start logo",
              dock.middleClick == 1 && dock.wheelWindows && !dock.wheelVolume && !dock.startLogo);
        check(L"Restore settings after display override", data::Save(L"settings.json", saved));
    }
}

// The headline player on a screen as wide as a laptop's, alone and beside live items: a long title keeps its room.
void DockDisplays::CheckLaptopHeadline(auto& check, const Json& original) {
    constexpr float kLaptops[] = {1280, 1536};  // 1920 across at 150 and 125 %
    for (const bool left : {false, true}) {
        Json laptop = original;
        laptop.Set("DockAlignLeft", Json::Of(left));
        laptop.Set("DockEdge", Json::Of(3.0));
        laptop.Set("DexDesktop", Json::Of(false));
        laptop.Set("ShowNowBar", Json::Of(true));
        laptop.Set("NowBarStyle", Json::Of(2.0));
        laptop.Set("NowBarStack", Json::Of(0.0));
        laptop.Set("NowBarRound", Json::Of(0.0));
        laptop.Set("NowBarDummyMedia", Json::Of(false));
        laptop.Set("MediaBesideTray", Json::Of(false));
        laptop.Remove("NowBarMediaWidth");
        for (const auto* key : {"LiveCall", "LivePhone", "LiveSteam", "LiveClaude", "LiveAntigravity", "LiveChatGPT", "LiveGemini", "LiveTransfer", "LivePrivacy", "LiveQuiet", "LiveCharging", "LiveBuds"})
            laptop.Set(key, Json::Of(false));
        data::Save(L"settings.json", laptop);
        for (const float wide : kLaptops) {
            style::Reload();
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(style::DockMonitor(), &info);
            Dock dock(false);
            DeregisterShellHookWindow(dock.apps.Handle());
            NowBar bar([&] { return dock.StartX(); }, [&] { return dock.Top(); });
            ActivityChips chips([&] {
                const auto line = bar.DockLine();
                return ActivityChips::Place{line.shown, line.media, line.right, line.bottom, line.top, line.gap, line.origin, line.centre, line.middle, line.roomLeft, line.roomRight, line.mediaWidth};
            }, [&] { return dock.Monitor(); });
            bar.reserve = [&](float gap, float media) { return chips.Reserved(gap, media); };
            bar.spaceChanged = [&](float length) { dock.SetMediaSpace(length + chips.SideLength(length > 0)); };
            bar.placed = [&] { chips.Refresh(); };
            bar.slot = [&] { return chips.MediaSlot(); };
            bar.round = [&] { return chips.MediaRound(); };
            bar.statusWide = [&] { return dock.StatusWide(); };
            bar.freeSpan = [&](float& from, float& to) {
                if (!dock.AppsLeft() || dock.AppsRight() < 0 || dock.StatusLeft() < 0) return false;
                from = dock.AppsRight();
                to = dock.StatusLeft();
                return true;
            };
            const auto sample = dock.all.empty() ? Dock::Item{} : dock.all.front();
            dock.all.resize(48, sample);
            const auto across = [&] { return (info.rcMonitor.right - info.rcMonitor.left) / dock.apps.Scale(); };
            dock.Layout();
            style::ProbeDockZoom(across() * style::DockZoom() / wide);  // the dock reads the settings when it is made
            for (const int live : {0, 1, 2}) {
                activity::Probe(live > 0);
                if (live == 1) activity::Dismiss(activity::Kind::Stopwatch);
                bar.ProbeShow(false);
                bar.media.title = L"A title that is a good deal longer than any capsule has room for, so that it runs along";
                dock.Layout();
                for (int pass = 0; pass < 2; ++pass) chips.Refresh(), bar.Refresh(), PumpAlignment(200);
                const auto box = bar.Fit(false);
                check(L"The dock is laid out on a screen as wide as a laptop's", std::abs(across() - wide) < 1);
                const float wanted = bar.HeadlineWidth(), gap = bar.DockLine().gap;
                char line[160];
                snprintf(line, sizeof(line), "%s %.1f wide, %zu live: %.1f of %.1f, room %.1f, beside it %.1f", left ? "left" : "centred", across(), activity::List().size(), box.w, wanted, gap,
                         chips.Reserved(gap, wanted));
                Log("laptop", line);
                check(L"The headline player keeps its length on a laptop's screen", box.w >= wanted - 1 && !chips.MediaRound());
                if (live == 2 && wide == kLaptops[0]) SaveProbeScreen(DataFolder() + (left ? L"\\laptop-left.png" : L"\\laptop-centred.png"));
            }
            activity::Probe(false);
            bar.placed = nullptr;
            bar.reserve = nullptr;
            bar.spaceChanged = nullptr;
            bar.statusWide = nullptr;
            bar.slot = nullptr;
            bar.freeSpan = nullptr;
            bar.round = nullptr;
        }
    }
    data::Save(L"settings.json", original);
    style::Reload();
}

bool DockDisplays::CheckAlignment() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array(), capacityScenes = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    Json original;
    PrepareAlignmentFixture(check, original);
    CheckStartAlignment(capacityScenes, check);
    // Centered bottom dock (laptop width): all three NowBar styles must reserve their configured media width.
    {
        Json centered = original;
        centered.Set("DockAlignLeft", Json::Of(false));
        centered.Set("DockEdge", Json::Of(3.0));
        centered.Set("DexDesktop", Json::Of(false));
        centered.Set("ShowNowBar", Json::Of(true));
        centered.Set("NowBarStack", Json::Of(0.0));
        centered.Set("NowBarRound", Json::Of(0.0));
        centered.Set("NowBarMediaWidth", Json::Of(260.0));
        centered.Set("NowBarDummyMedia", Json::Of(false));
        for (const auto* key : {"LiveCall", "LivePhone", "LiveSteam", "LiveClaude", "LiveAntigravity", "LiveChatGPT", "LiveGemini", "LiveTransfer", "LivePrivacy", "LiveQuiet", "LiveCharging", "LiveBuds"})
            centered.Set(key, Json::Of(false));
        check(L"Centered laptop fixture saved", data::Save(L"settings.json", centered));
        style::Reload();
        Dock dock(false);
        DeregisterShellHookWindow(dock.apps.Handle());
        NowBar bar([&] { return dock.StartX(); }, [&] { return dock.Top(); });
        ActivityChips chips([&] {
            const auto line = bar.DockLine();
            return ActivityChips::Place{line.shown, line.media, line.right, line.bottom, line.top, line.gap, line.origin, line.centre, line.middle, line.roomLeft, line.roomRight, line.mediaWidth};
        }, [&] { return dock.Monitor(); });
        bar.reserve = [&](float gap, float media) { return chips.Reserved(gap, media); };
        bar.spaceChanged = [&](float length) { dock.SetMediaSpace(length + chips.SideLength(length > 0)); };
        bar.placed = [&] { chips.Refresh(); };
        bar.statusWide = [&] { return dock.StatusWide(); };
        const auto originalItems = dock.all;
        const auto sample = dock.all.empty() ? Dock::Item{} : dock.all.front();
        dock.all.resize(48, sample);
        activity::Probe(false);
        for (int choice : {0, 1, 2}) {
            data::SetPreferenceNumber("NowBarStyle", choice);
            style::Reload();
            bar.ProbeShow(false);
            dock.Layout();
            bar.Reload();
            PumpAlignment(600);
            const auto folded = bar.Fit(false);
            const float gap = dock.StartX() / style::DockZoom() - 24.f;
            check(L"Centered bottom-left NowBar reserves configured width in all styles", dock.mediaSpace >= 259.f && gap >= 259.f);
            check(L"Centered bottom-left NowBar is not crushed below configured width", folded.w >= 259.f);
        }
        // With active live chips on a centered dock, chips also get bounded reserved room alongside media.
        data::SetPreferenceNumber("NowBarStyle", 1);
        style::Reload();
        activity::Probe(true);
        bar.ProbeShow(false);
        dock.Layout();
        bar.Reload();
        PumpAlignment(600);
        const float withChipsSpace = dock.mediaSpace;
        const auto withChipsFolded = bar.Fit(false);
        check(L"Centered dock reserves extra room for live chips beside media", withChipsSpace > 260.f && withChipsFolded.w >= 259.f);
        // Synthetic 1280 DIP laptop width check on MinimumApps math.
        dock.SetMediaSpace(260.f);
        const float laptopStatusAt = 1280.f - 220.f - dock.edgeGap;
        const float laptopMin = dock.MinimumApps(laptopStatusAt);
        const float laptopStartX = laptopMin - dock.startGap - 40.f;
        check(L"Laptop 1280 DIP MinimumApps gives full 260 DIP NowBar room", laptopStartX - 24.f >= 259.f && laptopMin < laptopStatusAt - 180.f);
        activity::Probe(false);
        dock.all = originalItems;
        bar.placed = nullptr;
        bar.reserve = nullptr;
        bar.spaceChanged = nullptr;
        bar.statusWide = nullptr;
    }
    CheckLaptopHeadline(check, original);
    return ApplyAlignmentSettings(passed, checks, capacityScenes, check, original);
}
}  // namespace otb
