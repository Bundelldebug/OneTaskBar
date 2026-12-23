#include "dock/DockDisplays.h"

#include <shellapi.h>
#include <filesystem>
#include <fstream>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "settings/SettingsModel.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
namespace {
void PumpDisplays(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
}  // namespace
void DockDisplays::CheckRevealedDock(auto& check, auto& dock) {
    // Start opened over the game, then an icon of the dock pressed: the press closes Start.
    dock.Conceal(true, false);
    dock.RevealFullscreen();
    dock.fullRevealAt = dock.usedAt = 0;
    GetCursorPos(&dock.restPoint);
    dock.pointerMovedAt = 0;
    dock.pressed = 0;
    dock.CheckAutoHide();
    check(L"Dock stays over a game until a pressed icon is let go", dock.fullRevealed && !dock.away);
    dock.pressed = -1;
    dock.usedAt = 0;
    dock.CheckAutoHide();
    check(L"Dock leaves the game again after the press", !dock.fullRevealed && dock.away);
    dock.Conceal(false, false);
}

void DockDisplays::CheckBorderless(auto& check, auto& dock, HWND cover) {
    dock.SetDisplayParts(true, true);
    const bool savedOption = dock.hideBorderless;
    SetWindowLongPtrW(cover, GWL_EXSTYLE, 0);
    ShowWindow(cover, SW_SHOWNOACTIVATE);
    dock.hideBorderless = false;
    dock.RecheckFullscreen(cover);
    check(L"Borderless detection is optional", !dock.concealedFull);
    dock.hideBorderless = true;
    dock.RecheckFullscreen(cover);
    check(L"Borderless entry without shell notification", dock.concealedFull && !dock.apps.Visible());
    ShowWindow(cover, SW_HIDE);
    dock.RecheckFullscreen(cover);
    dock.hideBorderless = savedOption;
}

static HWND ShowCover(const WNDCLASSW& coverType, const RECT& screen, const wchar_t* title) {
    HWND cover = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, coverType.lpszClassName, title, WS_POPUP,
                                 screen.left, screen.top, screen.right - screen.left,
                                 screen.bottom - screen.top, nullptr, nullptr, coverType.hInstance, nullptr);
    ShowWindow(cover, SW_SHOWNOACTIVATE);
    return cover;
}

void DockDisplays::CheckLeftOverlay(auto& check, auto& dock, HWND cover, const WNDCLASSW& coverType, const MONITORINFO& screen, int& exits) {
    // The game closed while Windows' own Start (or an overlay) still lies over the whole screen.
    HWND overlay = ShowCover(coverType, screen.rcMonitor, L"Owned overlay");
    dock.RecheckFullscreen(overlay);
    check(L"An overlay over a game leaves the dock away", dock.concealedFull);
    ShowWindow(cover, SW_HIDE);
    dock.RecheckFullscreen(overlay);
    check(L"An overlay left after the game does not hold the dock away", !dock.concealedFull && dock.apps.Visible() && exits == 2);
    DestroyWindow(overlay);
}

void DockDisplays::CheckWindowedCover(auto& check, auto& dock, HWND cover, const MONITORINFO& screen, int& exits) {
    // The game put into a window as large as the screen: the frame covers it, the picture does not.
    SetWindowLongPtrW(cover, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
    SetWindowPos(cover, nullptr, screen.rcMonitor.left - 8, screen.rcMonitor.top - 8, screen.rcMonitor.right - screen.rcMonitor.left + 16,
                 screen.rcMonitor.bottom - screen.rcMonitor.top + 16, SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    dock.RecheckFullscreen(cover);
    check(L"A captioned window as large as the screen brings the dock back", !dock.concealedFull && dock.apps.Visible() && exits == 3);
    ShowWindow(dock.apps.Handle(), SW_HIDE);
    dock.KeepShown();
    check(L"A dock hidden from outside is shown again", IsWindowVisible(dock.apps.Handle()));
}

// A maximized window minimised: Explorer reports fullscreen with the desktop, its taskbar or nothing in front.
void DockDisplays::CheckFalseReports(auto& check, auto& dock, HWND cover) {
    ShowWindow(cover, SW_SHOWNOACTIVATE);
    SetWindowLongPtrW(cover, GWL_STYLE, WS_POPUP | WS_CAPTION | WS_MAXIMIZE | WS_VISIBLE);
    bool stayed = true;
    for (HWND front : {FindWindowW(L"Progman", nullptr), FindWindowW(L"Shell_TrayWnd", nullptr), HWND(nullptr), cover}) {
        dock.FullscreenAppChanged(true, front);
        stayed = stayed && !dock.concealedFull && dock.apps.Visible() && dock.start.Visible() && dock.status.Visible();
    }
    check(L"A fullscreen report without a fullscreen app keeps the dock", stayed);
    SetWindowLongPtrW(cover, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    dock.LookForCover(cover);
    check(L"An app that covers the screen a moment later still sends it away", dock.concealedFull && !dock.apps.Visible() && dock.coverLooks == 0);
    dock.FullscreenAppChanged(false, nullptr);
    check(L"Its end brings the dock back", !dock.concealedFull && dock.apps.Visible());
}

void DockDisplays::CheckFullscreenExits(auto& check, auto& dock, HWND cover, const WNDCLASSW& coverType, const MONITORINFO& screen) {
    CheckFalseReports(check, dock, cover);
    int exits = 0;
    auto previous = dock.fullscreenChanged;
    dock.fullscreenChanged = [&](bool full) {
        if (!full) ++exits;
    };
    auto enter = [&] {
        ShowWindow(cover, SW_SHOWNOACTIVATE);
        dock.FullscreenAppChanged(true, cover);
        dock.RecheckFullscreen(cover);
        dock.RecheckFullscreen(nullptr);
        check(L"Fullscreen survives temporary focus loss", dock.concealedFull && !dock.apps.Visible());
    };
    enter();
    SetWindowPos(cover, nullptr, 0, 0, 320, 240, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
    dock.RecheckFullscreen(cover);
    check(L"Resize without shell exit restores apps and sides", !dock.concealedFull && dock.apps.Visible() &&
          dock.start.Visible() && dock.status.Visible() && exits == 1);
    SetWindowPos(cover, nullptr, 0, 0, screen.rcMonitor.right - screen.rcMonitor.left,
                 screen.rcMonitor.bottom - screen.rcMonitor.top, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
    enter();
    CheckLeftOverlay(check, dock, cover, coverType, screen, exits);
    enter();
    CheckWindowedCover(check, dock, cover, screen, exits);
    SetWindowLongPtrW(cover, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(cover, nullptr, screen.rcMonitor.left, screen.rcMonitor.top, screen.rcMonitor.right - screen.rcMonitor.left,
                 screen.rcMonitor.bottom - screen.rcMonitor.top, SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    enter();
    DestroyWindow(cover);
    PumpDisplays(900);
    check(L"Watchdog restores dock after owner closes without shell exit", !dock.concealedFull &&
          dock.apps.Visible() && dock.start.Visible() && dock.status.Visible() && exits == 4);
    dock.fullscreenChanged = previous;
}

void DockDisplays::CheckStandaloneStatus(auto& check, auto& dock, auto& bar, auto& manager, auto& chips) {
    check(L"Standalone status shows without dock or reservation", dock.status.Visible() && !dock.apps.Visible() && !dock.start.Visible() && dock.reservedBand == 0);
    PumpDisplays(100);
    check(L"Standalone status scene captured", SaveProbeWindow(dock.status.Handle(), DataFolder() + L"\\display-status-only.png"));
    dock.Conceal(true, false);
    dock.Conceal(false, false);
    check(L"Standalone status returns without resurrecting apps", dock.status.Visible() && !dock.apps.Visible() && !dock.start.Visible());
    WNDCLASSW coverType{};
    coverType.lpfnWndProc = DefWindowProcW;
    coverType.hInstance = GetModuleHandleW(nullptr);
    coverType.lpszClassName = L"OneTaskBar.ComponentFullscreenFixture";
    RegisterClassW(&coverType);
    MONITORINFO screen{sizeof(screen)};
    GetMonitorInfoW(dock.Monitor(), &screen);
    HWND cover = ShowCover(coverType, screen.rcMonitor, L"Owned component cover");
    manager.RefreshComponentFullscreen(cover);
    check(L"Component-only host hides behind a fullscreen owner without an appbar", dock.concealedFull && !dock.status.Visible());
    SetWindowLongPtrW(cover, GWL_STYLE, WS_POPUP | WS_CAPTION | WS_MAXIMIZE | WS_VISIBLE);
    check(L"Ordinary captioned maximize is not mistaken for fullscreen", !CoversComponent(cover, dock.Monitor()));
    SetWindowLongPtrW(cover, GWL_STYLE, WS_POPUP | WS_MAXIMIZE | WS_VISIBLE);
    check(L"Borderless maximize still counts as a fullscreen cover", CoversComponent(cover, dock.Monitor()));
    ShowWindow(cover, SW_HIDE);
    manager.RefreshComponentFullscreen(cover);
    check(L"Hidden fullscreen owner restores component-only status", !dock.concealedFull && dock.status.Visible() && !dock.apps.Visible());
    CheckBorderless(check, dock, cover);
    CheckFullscreenExits(check, dock, cover, coverType, screen);
    Surface drawn(L"One TaskBar check, only drawn", true, false);
    check(L"A surface that is only drawn lets the pointer through to the dock", SendMessageW(drawn.Handle(), WM_NCHITTEST, 0, 0) == HTTRANSPARENT);
    CheckRevealedDock(check, dock);
    bar.SetDisplayAllowed(true);
    PumpDisplays(100);
    check(L"Allowed media returns with shared media preserved", bar.shown && bar.media.active && bar.DockLine().shown);
    check(L"Allowed media scene captured", SaveProbeWindow(bar.Handle(), DataFolder() + L"\\display-media-on.png"));
    check(L"Allowed display restores timer and stopwatch chips", IsWindowVisible(chips.Handle()));
    bar.SetDisplayAllowed(false);
    activity::Probe(false);
    bar.placed = nullptr;
}

bool DockDisplays::SetDisplayFixture(bool& passed, auto& checks, auto& check, auto& original) {
    activity::Shutdown();
    settings::Prefs prefs;
    prefs.Load();
    settings::Host host;
    std::string changed;
    host.changed = [&](const auto& key) { changed = key; };
    auto sections = settings::BuildSections({&prefs, &host, [](const auto&) {}, [] {}, nullptr});
    int choices = 0;
    for (auto& section : sections) {
        for (auto& block : section.blocks) {
            if (block.title != L"상태 알약 표시 모니터" && block.title != L"라이브 액티비티 표시 모니터") continue;
            const char* key = block.title == L"상태 알약 표시 모니터" ? "StatusMonitor" : "NowBarMonitor";
            block.set(1);
            check(L"Actual display settings callback stores all selection", prefs.Text(key) == L"@all" && changed == key);
            block.set(2);
            check(L"Actual display settings callback stores primary selection", prefs.Text(key) == L"@primary");
            ++choices;
        }
    }
    check(L"Both display choices are present", choices == 2);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Two synthetic display identities plus real owned component visibility/routing on one physical display; no input/appbar registration; physical second display not tested")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"display-parts.json", std::ios::binary) << report.Serialize();
    return passed;
}

void DockDisplays::CheckLegacyRouting(auto& check) {
    std::vector<Display> screens{{reinterpret_cast<HMONITOR>(1), L"one", true, L"id:one"},
                                 {reinterpret_cast<HMONITOR>(2), L"two", false, L"id:two"}};
    auto all = Plan(screens, L"", L"", L"");
    check(L"Legacy unset selection preserves all dock components", all.size() == 2 && all[0].apps && all[0].media && all[0].status && all[1].apps && all[1].media && all[1].status);
    auto separate = Plan(screens, L"@primary", L"id:TWO", L"@primary");
    check(L"Selected media gets a host without duplicating dock apps", separate.size() == 2 && separate[0].apps && !separate[0].media && separate[0].status && !separate[1].apps && separate[1].media && !separate[1].status);
    separate = Plan(screens, L"id:two", L"@primary", L"@primary");
    check(L"Status and media can occupy a display without the taskbar", separate.size() == 2 && !separate[0].apps && separate[0].status && separate[0].media && separate[1].apps && !separate[1].media && !separate[1].status);
    auto fallback = Plan(screens, L"@primary", L"id:unplugged", L"id:unplugged");
    check(L"Disconnected component selection falls back to primary", fallback.size() == 1 && fallback[0].display.primary && fallback[0].media && fallback[0].status);
    auto any = Plan(screens, L"@primary", L"@all", L"@all");
    check(L"All displays can show components independently", any.size() == 2 && !any[1].apps && any[1].media && any[1].status);
    std::reverse(screens.begin(), screens.end());
    check(L"Stable identity survives enumeration order changes", Resolve(screens, L"id:two").front().device == L"two" && Resolve(screens, L"@primary").front().device == L"one");
    check(L"No display produces no hosts", Plan({}, L"", L"@all", L"@primary").empty());
}

void DockDisplays::CheckStatusPolicy(auto& check, auto& dock, auto& bar, auto& chips) {
    bar.placed = [&] { chips.Refresh(); };
    activity::Probe(true);
    bar.ProbeShow(false);
    PumpDisplays(100);
    dock.SetDisplayParts(true, false);
    check(L"Status policy hides surface but retains apps", !dock.status.Visible() && dock.apps.Visible() && dock.start.Visible());
    dock.Conceal(true, false);
    dock.Conceal(false, false);
    check(L"Fullscreen return cannot undo hidden status policy", !dock.status.Visible() && dock.apps.Visible());
    check(L"Hidden status has no hit target", dock.HitStatus(100) == -1);
    bar.SetDisplayAllowed(false);
    check(L"Media policy hides capsule and activity line", !bar.shown && !IsWindowVisible(bar.Handle()) && !bar.DockLine().shown);
    bar.Conceal(true);
    bar.Conceal(false);
    check(L"Conceal return cannot undo media display policy", !bar.shown && !bar.DockLine().shown);
    check(L"Hidden display also hides timer and stopwatch chips", !IsWindowVisible(chips.Handle()));
}

bool DockDisplays::CheckParts() {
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
    CheckLegacyRouting(check);

    Json original;
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("Animations", Json::Of(false));
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("DesktopStyle", Json::Of(0.0));
    fixture.Set("ShowNowBar", Json::Of(true));
    fixture.Set("DockMonitor", Json::Of(std::wstring(L"@primary")));
    fixture.Set("NowBarMonitor", Json::Of(std::wstring(L"@primary")));
    fixture.Set("StatusMonitor", Json::Of(std::wstring(L"@primary")));
    check(L"Copied fixture settings saved", data::Save(L"settings.json", fixture));
    style::Reload();
    {
        Dock dock(false);
        NowBar bar([&] { return dock.StartX(); }, [&] { return dock.Top(); });
        DockDisplays manager(dock, bar, false, nullptr);
        ActivityChips chips([&] {
            const auto line = bar.DockLine();
            return ActivityChips::Place{line.shown, line.media, line.right, line.bottom, line.top, line.gap};
        }, [&] { return dock.Monitor(); });
        CheckStatusPolicy(check, dock, bar, chips);
        check(L"Hidden media stops animation clocks", !FrameClock::Instance().Running(&bar) && !FrameClock::Instance().Running(&bar.activity) && !bar.titleTimer);
        dock.SetDisplayParts(false, true);
        CheckStandaloneStatus(check, dock, bar, manager, chips);
    }
    return SetDisplayFixture(passed, checks, check, original);
}
}  // namespace otb
