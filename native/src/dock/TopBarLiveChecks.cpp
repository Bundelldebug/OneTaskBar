#include "dock/TopBar.h"
#include <commctrl.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include "core/Log.h"
#include "dock/LiveActivityDrop.h"
#include "dock/MediaDrop.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "ui/LiveActivityView.h"

namespace otb {
namespace {
void AdvanceCards(DWORD length) {
    const auto until = GetTickCount64() + length;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < until);
}
}

void TopBar::CheckRetainedSource(auto& fixture, auto& check, auto& bar, auto& tap, auto& items, const HWND& old) {
    AdvanceCards(60);
    check(L"Switching retains the old picture during a finite transition", IsWindowVisible(old) && bar.activityDrop && IsWindowVisible(bar.activityDrop->Handle()));
    check(L"Source transition captured", SaveProbeScreen(DataFolder() + L"\\topbar-live-transition.png"));
    AdvanceCards(900);
    check(L"The outgoing card retires and the requested card remains", !IsWindowVisible(old) && bar.activityDrop && bar.activityDrop->Visible() && bar.activityDrop->SourceKey() == activity::Key(items.back()));
    check(L"Replacement live card captured", bar.activityDrop && SaveProbeWindow(bar.activityDrop->Handle(), DataFolder() + L"\\topbar-live-second.png"));
    bool rapid = true;
    for (int i = 0; i < 8; ++i) {
        const int source = i % 2;
        rapid = tap(source) && bar.activityDrop && bar.activityDrop->SourceKey() == activity::Key(items[size_t(source)]) && rapid;
        AdvanceCards(35);
    }
    AdvanceCards(900);
    check(L"Rapid changes finish on the last selected source", rapid && bar.activityDrop && bar.activityDrop->Visible() && bar.activityDrop->SourceKey() == activity::Key(items.back()));
    check(L"Tapping the same source starts closing its card", tap(1) && bar.activityDrop && !bar.activityDrop->Visible());
    AdvanceCards(700);
    check(L"Same-source close retires both pictures and frame work", bar.activityDrop && !IsWindowVisible(bar.activityDrop->Handle()) && (!bar.previousActivityDrop || !IsWindowVisible(bar.previousActivityDrop->Handle())) && !FrameClock::Instance().Running(bar.activityDrop.get()));
    bar.ProbeMedia();
    AdvanceCards(500);
    const HWND player = bar.drop ? bar.drop->Handle() : nullptr;
    const bool fromMedia = tap(0);
    AdvanceCards(40);
    check(L"Media folds while the new activity opens", fromMedia && IsWindowVisible(player) && bar.activityDrop && bar.activityDrop->Visible());
    AdvanceCards(800);
    check(L"Media-to-activity transition retires the player", !IsWindowVisible(player) && bar.activityDrop && bar.activityDrop->Visible());
    tap(1);
    bar.Conceal(true);
    AdvanceCards(600);
    check(L"Concealment cancels both live card hosts without reopening", bar.activityDrop && !IsWindowVisible(bar.activityDrop->Handle()) && (!bar.previousActivityDrop || !IsWindowVisible(bar.previousActivityDrop->Handle())));
    fixture.Set("Animations", Json::Of(false));
    check(L"No-motion fixture saved", data::Save(L"settings.json", fixture));
    style::Reload();
    bar.Conceal(false);
    const bool instant = tap(0) && tap(1);
    check(L"Disabled animation switches directly to the requested source", instant && bar.activityDrop && bar.activityDrop->Visible() && bar.activityDrop->SourceKey() == activity::Key(items.back()) && (!bar.previousActivityDrop || !IsWindowVisible(bar.previousActivityDrop->Handle())));
    bar.HideActivities();
}

static void CheckLoadingCard(auto& check) {
    activity::Item ai;
    ai.kind = activity::Kind::ChatGPT;
    ai.title = L"AI";
    ai.progress = -1;
    ai.running = true;
    LiveActivityDrop loading;
    loading.Show(ai, float(GetSystemMetrics(SM_CXSCREEN)) / 2);
    int frames = 0;
    // Its frames come from the frame clock, straight to the window.
    const auto count = [](HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR into) -> LRESULT {
        if (message == WM_TIMER && w == LiveActivityDrop::kBar) ++*reinterpret_cast<int*>(into);
        return DefSubclassProc(window, message, w, l);
    };
    SetWindowSubclass(loading.Handle(), count, 1, DWORD_PTR(&frames));
    constexpr int kFirst = 390;  // ms, before the first look at the activity
    RunMessagesFor(kFirst);
    check(L"AI loading card moves with the display before its first data refresh", frames >= FrameClock::Instance().Rate() * kFirst / 1000 / 2 && loading.Visible());
    // A file window or a dragged window runs messages in a loop of Windows' own: the card goes on there.
    KillTimer(loading.Handle(), LiveActivityDrop::kLook);  // the made-up activity is not in the list and would close it
    frames = 0;
    const auto until = GetTickCount64() + 700;
    while (GetTickCount64() < until) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(3);
    }
    check(L"AI loading card goes on while Windows runs the messages", frames >= 15);
    RemoveWindowSubclass(loading.Handle(), count, 1);
    check(L"Loading card captured", SaveProbeWindow(loading.Handle(), DataFolder() + L"\\loading-card.png"));
    loading.HideNow();
}

static void WriteLiveReport(bool passed, Json& checks) {
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Own topbar pointer messages and synthetic Clock and AI loading state; no global input, source invocation or live settings writes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"topbar-live-cards.json") << report.Serialize();
}

bool TopBar::CheckClockSources(auto& original, auto& fixture, bool& passed, auto& checks, auto& check) {
    {
        TopBar bar(false);
        bar.probe = true;
        bar.media = MediaSession::State{};
        bar.ReadActivities();
        bar.Layout();
        auto tap = [&](int index) {
            const int id = 1000 + index;
            const auto found = std::find_if(bar.parts.begin(), bar.parts.end(), [=](const auto& part) { return part.id == id; });
            if (found == bar.parts.end()) return false;
            const auto at = MAKELPARAM(int((found->left + found->width / 2) * bar.right->Scale()), int(Height() / 2 * bar.right->Scale()));
            SendMessageW(bar.right->Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessageW(bar.right->Handle(), WM_LBUTTONUP, 0, at);
            return true;
        };
        const auto items = activity::List();
        check(L"Clock sources are available in the DeX activity strip", items.size() == 2 && bar.activities.size() == 2);
        const bool first = tap(0);
        AdvanceCards(600);
        check(L"An actual topbar tap opens its live card", first && bar.activityDrop && bar.activityDrop->Visible() && bar.activityDrop->SourceKey() == activity::Key(items.front()));
        check(L"Initial live card captured", bar.activityDrop && SaveProbeWindow(bar.activityDrop->Handle(), DataFolder() + L"\\topbar-live-first.png"));
        const HWND old = bar.activityDrop ? bar.activityDrop->Handle() : nullptr;
        check(L"The next source opens on the replacement host", tap(1) && bar.activityDrop && bar.activityDrop->Handle() != old && bar.activityDrop->SourceKey() == activity::Key(items.back()));
        CheckRetainedSource(fixture, check, bar, tap, items, old);
    }
    CheckLoadingCard(check);
    activity::Probe(false);
    activity::Shutdown();
    LauncherPanel::KeepOnDeactivate(false);
    check(L"Isolated settings restored", data::Save(L"settings.json", original));
    style::Reload();
    WriteLiveReport(passed, checks);
    return passed;
}

void TopBar::CheckDexTimer(auto& check) {
    activity::Item sample;
    sample.kind = activity::Kind::Timer;
    sample.seconds = 125.1;
    check(L"DeX timer label contains the remaining numeric time", live_view::CompactText(sample) == L"02:06");
    sample.kind = activity::Kind::Stopwatch;
    sample.seconds = 125.9;
    check(L"DeX stopwatch label contains elapsed numeric time", live_view::CompactText(sample) == L"02:05");
    for (const auto kind : {activity::Kind::Claude, activity::Kind::Antigravity, activity::Kind::ChatGPT, activity::Kind::Gemini,
                            activity::Kind::Strata, activity::Kind::LMStudio, activity::Kind::OpenCode}) {
        sample.kind = kind;
        sample.title = L"An app title cannot replace its response age";
        check(L"DeX AI label shows the response wait duration", live_view::CompactText(sample) == L"02:05");
    }
    sample.kind = activity::Kind::Transfer;
    sample.detail = L"56% · 2MB/s";
    check(L"DeX transfer retains real progress and speed", live_view::CompactText(sample) == sample.detail);
    LauncherPanel::KeepOnDeactivate(true);
    activity::Probe(true);
}

bool TopBar::CheckLiveCards() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    const auto original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto fixture = original;
    fixture.Set("DexDesktop", Json::Of(true));
    fixture.Set("TopStatusBar", Json::Of(true));
    fixture.Set("ShowNowBar", Json::Of(true));
    fixture.Set("Animations", Json::Of(true));
    fixture.Set("FluidMotion", Json::Of(0.0));
    fixture.Set("FluidMotionSpeed", Json::Of(100.0));
    fixture.Set("ChargeAnimation", Json::Of(false));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    CheckDexTimer(check);
    return CheckClockSources(original, fixture, passed, checks, check);
}
}
