#include "system/PinnedTray.h"
#include "system/PinnedTrayRead.h"
#include "system/TrayPixels.h"
#include <atomic>
#include <thread>
#include "dock/PinnedTrayView.h"
#include "dock/Dock.h"
#include "dock/TopBar.h"
#include "dock/TrayPanel.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include <commctrl.h>
#include <filesystem>
#include <fstream>

namespace otb::tray_detail {
TrayIconImage IconFromExecutable(const std::wstring& executable);
}

namespace otb::pinned_checks {
struct Fixture {
    unsigned left = 0, context = 0;
    COLORREF status = RGB(230, 50, 65);
};
void Pump(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(5);
    }
}
void Icon(HDC dc, const RECT& bounds, int id, const Fixture& fixture) {
    HBRUSH back = CreateSolidBrush(RGB(25, 28, 34));
    FillRect(dc, &bounds, back);
    DeleteObject(back);
    int x = (bounds.left + bounds.right) / 2, y = (bounds.top + bounds.bottom) / 2;
    COLORREF color = id == 2 ? fixture.status : id == 1 ? RGB(45, 205, 110) : id == 4 ? RGB(235, 235, 235) : RGB(50, 120, 245);
    HBRUSH ink = CreateSolidBrush(color);
    HGDIOBJ old = SelectObject(dc, ink), pen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, x - 9, y - 9, x + 9, y + 9);
    SelectObject(dc, old);
    SelectObject(dc, pen);
    DeleteObject(ink);
}
LRESULT CALLBACK Button(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (message == WM_CONTEXTMENU) {
        ++reinterpret_cast<Fixture*>(data)->context;
        return 0;
    }
    return DefSubclassProc(window, message, w, l);
}
LRESULT CALLBACK Root(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* fixture = reinterpret_cast<Fixture*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        fixture = static_cast<Fixture*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(fixture));
    }
    if (message == WM_DRAWITEM && fixture) {
        auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(l);
        Icon(draw->hDC, draw->rcItem, int(draw->CtlID), *fixture);
        return TRUE;
    }
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED && fixture) {
        ++fixture->left;
        return 0;
    }
    if (message == WM_PRINT && fixture) {
        HDC dc = reinterpret_cast<HDC>(w);
        RECT bounds{};
        GetClientRect(window, &bounds);
        HBRUSH back = CreateSolidBrush(RGB(25, 28, 34));
        FillRect(dc, &bounds, back);
        DeleteObject(back);
        for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            if (!IsWindowVisible(child))
                continue;
            GetWindowRect(child, &bounds);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&bounds), 2);
            Icon(dc, bounds, GetDlgCtrlID(child), *fixture);
        }
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
HWND Add(HWND root, Fixture& fixture, int id, int x, const wchar_t* name) {
    HWND button = CreateWindowExW(0, L"BUTTON", name, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, x, 0, 48, 48,
                                  root, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(button, Button, 1, reinterpret_cast<DWORD_PTR>(&fixture));
    return button;
}
bool Wait(const std::function<bool()>& done, DWORD timeout = 4000) {
    auto end = GetTickCount64() + timeout;
    while (GetTickCount64() < end && !done())
        Pump(30);
    return done();
}
}

namespace otb {
class PinnedTrayChecks {
public:
    static bool Popup(TrayPanel& panel) {
        return SaveProbeWindow(panel.surface.Handle(), DataFolder() + L"\\pinned-more.png");
    }
    static void Refresh(TrayPanel& panel, auto& record) {
        if (panel.items.size() != 4 || panel.bitmaps.size() != 4 || panel.pinnedKeys.size() != 4) {
            record(L"Popup ready for refresh checks", false);
            return;
        }
        auto retained = panel.bitmaps[0];
        panel.hover = panel.down = 0;
        panel.presses[0].Down();
        panel.items[1].image = {};
        panel.UpdateTrayItems();
        record(L"Status update retains hover and held press", panel.hover == 0 && panel.down == 0);
        record(L"Unchanged tray artwork stays uploaded", retained && !panel.bitmaps.empty() && panel.bitmaps[0].Get() == retained.Get());
        record(L"Changed artwork refreshed", panel.items.size() == 4 && panel.items[1].image.width > 0);
        record(L"Pressed popup picture", SaveProbeWindow(panel.surface.Handle(), DataFolder() + L"\\pinned-held.png"));
        LRESULT result = 0;
        panel.Message(WM_MOUSELEAVE, 0, 0, result);
        record(L"Leaving cancels held press", panel.down == -1 && panel.hover == -1);
        if (panel.pinnedKeys.size() != 4) return;
        panel.hover = panel.down = 0;
        panel.pinnedKeys.front() = L"stale-fixture";
        panel.UpdateTrayItems();
        record(L"Replaced pin cancels held press", panel.down == -1 && panel.hover == -1);
        if (panel.items.size() != 4 || panel.pinnedKeys.size() != 4) return;
        panel.items.pop_back();
        panel.pinnedKeys.pop_back();
        panel.UpdateTrayItems();
        record(L"Popup reflows without replaying entrance", panel.Count() == 4 && panel.shown.value > .99f);
    }
    // A press and release on the status pill's own keys: the pinned strip must not take the host's capture.
    static bool Clicks(Dock& dock) {
        using namespace pinned_checks;
        int tray = 0, notice = 0;
        auto oldTray = dock.trayAction, oldNotice = dock.noticeAction;
        dock.SetTrayAction([&] { ++tray; });
        dock.SetNoticeAction([&] { ++notice; });
        dock.ApplySettings();
        dock.Layout();
        Pump(60);
        float scale = dock.status.Scale();
        for (float x : {23.f, dock.clockX + dock.clockWidth / 2}) {
            LPARAM at = MAKELPARAM(int(x * scale), int(22 * scale));
            SendMessageW(dock.status.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessageW(dock.status.Handle(), WM_LBUTTONUP, 0, at);
        }
        dock.SetTrayAction(oldTray);
        dock.SetNoticeAction(oldNotice);
        return tray == 1 && notice == 1;
    }
private:
    static void CheckNormalTray(auto& source, auto& record, Json& fixture) {
        using namespace pinned_checks;
        Dock dock(false);
        dock.SetPinnedTray(source);
        Wait([&] { return dock.pinnedTray.Count() == source->Items().size(); });
        Pump(300);
        record(L"Normal dock inserts the strip before Quick without overlapping its clock",
               dock.quickX == 39 + dock.pinnedTray.Length() && dock.powerX > dock.quickX &&
               dock.clockX >= dock.extrasX && dock.HitStatus(int((39 + 10) * dock.status.Scale())) == -1);
        record(L"Dock status keys still click beside the pins", Clicks(dock));
        record(L"Normal dock picture", SaveProbeWindow(dock.status.Handle(), DataFolder() + L"\\pinned-dock.png"));
        for (int edge : {0, 1, 2, 3}) {
            fixture.Set("DockEdge", Json::Of(double(edge)));
            data::Save(L"settings.json", fixture);
            style::Reload();
            dock.ApplySettings();
            dock.Layout();
            Pump(60);
            record(L"Four-edge strip and Quick have separate targets",
                   dock.pinnedTray.Length() > 0 && dock.powerX > dock.quickX &&
                   (style::DockVertical() ? dock.SideStatusHit(30) == -1 : dock.HitStatus(int(45 * dock.status.Scale())) == -1));
            if (edge == 0)
                record(L"Side dock picture", SaveProbeWindow(dock.status.Handle(), DataFolder() + L"\\pinned-side.png"));
        }
        dock.SetPinnedTray({});
        record(L"Switching to a top host removes dock copies", dock.pinnedTray.Count() == 0 && dock.pinnedTray.Length() == 0);
        record(L"Dock status keys click with no pinned icons", Clicks(dock));
    }

    static void CheckDexTray(auto& source, auto& record) {
        using namespace pinned_checks;
        TopBar top(false);
        top.SetPinnedTray(source);
        Wait([&] { return top.pinnedTray.Count() == source->Items().size(); });
        Pump(100);
        float trayEnd = 0, statusStart = 0;
        for (const auto& part : top.parts) {
            if (part.id == 6)
                trayEnd = part.left + part.width;
            if (part.id == 7)
                statusStart = part.left;
        }
        record(L"Dex strip fits between hidden-icons key and power capsule", statusStart == trayEnd + top.pinnedTray.Length());
        record(L"Dex strip picture", SaveProbeWindow(top.right->Handle(), DataFolder() + L"\\pinned-topbar.png"));
        top.Conceal(true);
        Pump(150);
        unsigned captures = source->Counts().captures;
        Pump(1200);
        record(L"Hidden host stops source captures", source->Counts().captures == captures);
        top.Conceal(false);
    }

public:

    static void Hosts(const std::shared_ptr<PinnedTraySource>& source, const std::function<void(const wchar_t*, bool)>& record) {
        using namespace pinned_checks;
        Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
        Json fixture = original;
        fixture.Set("DexDesktop", Json::Of(false));
        fixture.Set("DockAutoHide", Json::Of(false));
        fixture.Set("TopStatusBar", Json::Of(false));
        fixture.Set("DockEdge", Json::Of(3.0));
        data::Save(L"settings.json", fixture);
        style::Reload();
        {
            CheckNormalTray(source, record, fixture);
        }
        fixture.Set("DexDesktop", Json::Of(true));
        fixture.Set("TopStatusBar", Json::Of(true));
        data::Save(L"settings.json", fixture);
        style::Reload();
        {
            CheckDexTray(source, record);
        }
        record(L"Host checks restore copied preferences", data::Save(L"settings.json", original));
        style::Reload();
    }
};

void PinnedTraySource::CheckTrayNameChange(auto& record, auto& fixture, HWND& root, HWND& beta, auto& host, auto& view,
    auto& source, auto& click, std::wstring& stale) {
    using namespace pinned_checks;
    // A rejected click should also refresh a label-only change.
    record(L"Name changes refresh identity", Wait([&] {
        auto next = source->Items();
        return next.size() == 4 && next[0].key != stale;
    }));
    SetWindowPos(root, nullptr, 50000, 260, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    Pump(150);
    auto hidden = source->Items();
    if (!hidden.empty())
        source->Invoke(hidden[0].key, false);
    record(L"A whole off-screen source still invokes its owned pin", Wait([&] { return fixture.left == 2; }));
    SetWindowPos(root, nullptr, 50, 260, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    Pump(150);
    view.Update();
    TrayPanel panel;
    view.Layout(8, 24, false, 44);
    record(L"Compact capacity reserves a reachable more key", view.HasMore() && view.Length() == 24);
    view.more = [&](const RECT& anchor) { panel.TogglePinned(anchor, true, source); };
    click(WM_LBUTTONDOWN);
    click(WM_LBUTTONUP);
    Pump(750);
    record(L"More opens all pins without opening Explorer overflow", panel.Visible() && panel.Count() == 4);
    record(L"More picture includes colored and contrasting monochrome icons", PinnedTrayChecks::Popup(panel));
    PinnedTrayChecks::Refresh(panel, record);
    panel.Close();
    view.Detach();
    host.Hide();
    PinnedTrayChecks::Hosts(source, record);
    DestroyWindow(beta);
    view.Attach(host.Handle(), source);
    host.Show();
    record(L"Removed icons disappear after rediscovery", Wait([&] { return view.Count() == 3; }));
    DestroyWindow(root);
    root = nullptr;
    record(L"Destroyed source clears icons without invoking another root", Wait([&] { return view.Count() == 0; }));
}

bool PinnedTraySource::FinishTrayReport(bool& passed, auto& checks, HWND& root, auto& host, auto& source) {
    using namespace pinned_checks;
    host.OnMessage({});
    host.Hide();
    auto counts = source->Counts();
    source.reset();
    if (root)
        DestroyWindow(root);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned UIA source and messages only; no real tray invocation, pin or notification registration changes")));
    report.Set("scans", Json::Of(double(counts.scans)));
    report.Set("captures", Json::Of(double(counts.captures)));
    report.Set("publications", Json::Of(double(counts.publications)));
    report.Set("actions", Json::Of(double(counts.actions)));
    report.Set("rejected", Json::Of(double(counts.rejected)));
    std::ofstream out(std::filesystem::path(DataFolder() + L"\\pinned-tray-checks.json"), std::ios::binary);
    out << report.Serialize();
    return passed;
}

void PinnedTraySource::CheckStalledTray(auto& record, HWND& root) {
    using namespace pinned_checks;
    // Deliberately stop dispatching to this fixture while a worker tests the real capture path.
    // If the timeout regresses, pumping resumes before join so the check fails rather than hanging.
    std::atomic<bool> skipped = false;
    std::thread blocked([&] {
        tray_detail::Frame frame;
        skipped = !frame.Read(root);
    });
    Sleep(400);
    const bool timedOut = skipped.load();
    Pump(200);
    blocked.join();
    record(L"Unresponsive source is skipped before synchronous capture", timedOut);
}

void PinnedTraySource::CheckTrayPress(auto& record, auto& fixture, HWND& beta, auto& host, auto& source, auto& click) {
    using namespace pinned_checks;
    click(WM_LBUTTONDOWN);
    click(WM_LBUTTONUP);
    record(L"Left press invokes the owned source button once", Wait([&] { return fixture.left == 1; }));
    click(WM_RBUTTONUP);
    record(L"Right press sends context menu only to the owned source", Wait([&] { return fixture.context == 1; }));
    click(WM_LBUTTONDOWN);
    SendMessageW(host.Handle(), WM_CANCELMODE, 0, 0);
    click(WM_LBUTTONUP);
    Pump(80);
    record(L"Cancelled contact cannot invoke an icon", fixture.left == 1);
    const auto beforeBurst = source->Counts();
    for (int i = 0; i < 128; ++i) {
        SetWindowTextW(beta, (L"Status " + std::to_wstring(i)).c_str());
        SetWindowPos(beta, nullptr, i % 2, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
    }
    record(L"Rapid provider changes converge without host resubscription", Wait([&] {
        auto current = source->Items();
        return current.size() == 4 && current.front().name == L"Status 127";
    }));
    record(L"Status burst causes at most two discoveries", source->Counts().scans - beforeBurst.scans <= 2);
}

void PinnedTraySource::CheckTrayRead(auto& record, auto& fixture, HWND& root, HWND& beta, auto& host, auto& view,
    auto& source, auto& draw) {
    using namespace pinned_checks;
    host.Show();
    bool loaded = Wait([&] { return view.Count() == 4; });
    record(L"Actual UIA reads all four owned buttons", loaded);
    auto items = source->Items();
    if (loaded) {
        record(L"Pinned order follows physical Windows order", items[0].name == L"Fixture Beta" && items[1].name == L"Fixture Alpha");
        record(L"Masked source wider than 2048 preserves all colored pictures", items[0].image.width > 0 && items[1].image.width > 0 && items[2].image.width > 0);
        draw();
        Pump(150);
        record(L"Inline picture", SaveProbeWindow(host.Handle(), DataFolder() + L"\\pinned-inline.png"));
        size_t builds = view.BitmapBuilds();
        unsigned publications = source->Counts().publications;
        for (int i = 0; i < 20; ++i)
            draw();
        Pump(1200);
        record(L"Unchanged refresh reuses bitmaps and posts no UI update", view.BitmapBuilds() == builds && source->Counts().publications == publications);
        fixture.status = RGB(245, 185, 25);
        InvalidateRect(beta, nullptr, TRUE);
        record(L"Live status artwork refreshes on the source worker", Wait([&] {
            auto next = source->Items();
            return next.size() == 4 && !(next[0].image == items[0].image);
        }));
        record(L"Status colors are retained", SaveProbeWindow(host.Handle(), DataFolder() + L"\\pinned-status.png"));
        auto click = [&](UINT message, int x = 20) {
            SendMessageW(host.Handle(), message, 0, MAKELPARAM(int(x * host.Scale()), int(22 * host.Scale())));
        };
        CheckTrayPress(record, fixture, beta, host, source, click);
        auto afterBurst = source->Items();
        std::wstring stale = afterBurst.empty() ? items[0].key : afterBurst.front().key;
        SetWindowTextW(beta, L"Renamed owned Beta");
        source->Invoke(stale, false);
        record(L"A stale label/key never invokes the replacement", Wait([&] { return source->Counts().rejected > 0; }) && fixture.left == 1);
        CheckTrayNameChange(record, fixture, root, beta, host, view, source, click, stale);
    }
    view.Detach();
}

void PinnedTraySource::PumpTrayView(auto& host, auto& view, auto& draw) {
    using namespace pinned_checks;
    host.OnMessage([&](UINT message, WPARAM, LPARAM point, LRESULT&) {
        if (message == kChanged) {
            view.Update();
            view.Layout(8, 240, false, 44);
            draw();
            return true;
        }
        return view.Message(message, point, host.Scale());
    });
}

void PinnedTraySource::CheckPeerFilter(auto& record) {
    using namespace pinned_checks;
    record(L"XAML filters retain app pins and exclude native system duplicates",
           pinned_detail::Peer(L"SystemTrayIcon", L"SystemTray.NotifyIcon", false) &&
           !pinned_detail::Peer(L"SystemTrayIcon", L"SystemTray.OmniButton", false) &&
           !pinned_detail::Peer(L"SystemTrayIcon", L"SystemTray.NormalButton", false) &&
           !pinned_detail::Peer(L"Appid: sample", L"Taskbar.TaskListButton", false));
}

bool PinnedTraySource::ExerciseClassicTray(bool& passed, auto& checks, auto& record) {
    using namespace pinned_checks;
    CheckPeerFilter(record);
    record(L"Classic notification toolbar remains supported", pinned_detail::Peer(L"23", L"ToolbarWindow32", true) &&
           !pinned_detail::Peer(L"Chevron", L"ToolbarWindow32", true));
    Fixture fixture;
    WNDCLASSW type{};
    type.lpfnWndProc = Root;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBarPinnedFixture";
    RegisterClassW(&type);
    HWND root = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName, L"Owned tray source",
                                WS_POPUP, 50, 260, 3000, 48, nullptr, nullptr, type.hInstance, &fixture);
    SetLayeredWindowAttributes(root, 0, 0, LWA_ALPHA);
    ShowWindow(root, SW_SHOWNOACTIVATE);
    Add(root, fixture, 1, 48, L"Fixture Alpha");
    HWND beta = Add(root, fixture, 2, 0, L"Fixture Beta");
    Add(root, fixture, 3, 96, L"Fixture Gamma");
    Add(root, fixture, 4, 144, L"Fixture monochrome");
    CheckStalledTray(record, root);
    Surface host(L"Owned pinned icons", false, true);
    host.Place(240, 340, 360, 56);
    PinnedTrayView view;
    auto source = ForFixture(root);
    record(L"Fixture source rejects foreign HWNDs", !ForFixture(FindWindowW(L"Shell_TrayWnd", nullptr)));
    auto draw = [&] {
        host.Draw([&](ID2D1DeviceContext* context) {
            context->Clear(D2D1::ColorF(0xF2F5F8));
            view.Draw(context, D2D1::ColorF(0x18202A));
        });
    };
    view.repaint = draw;
    view.Attach(host.Handle(), source);
    PumpTrayView(host, view, draw);
    CheckTrayRead(record, fixture, root, beta, host, view, source, draw);
    return FinishTrayReport(passed, checks, root, host, source);
}

// Opt-in live Explorer check. Never invoke an app icon or save its name or pixels.
bool CheckLiveTray() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    for (auto name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"})
        if (IsWindowVisible(FindWindowW(name, nullptr))) return false;
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) return false;
    RECT anchor{work.right - 180, work.bottom - 48, work.right - 148, work.bottom};
    TrayPanel panel;
    bool failed = false, stable = true;
    panel.failed = [&] { failed = true; };
    auto sample = [&] {
        pinned_checks::Pump(5);
        RECT current{};
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &current, 0) || !EqualRect(&work, &current)) stable = false;
    };
    for (int round = 0; round < 3; ++round) {
        const auto start = GetTickCount64();
        panel.Toggle(anchor, false);
        while (!failed && !panel.Visible() && GetTickCount64() - start < 3500) sample();
        const auto elapsed = GetTickCount64() - start;
        const auto count = panel.Count();
        for (int i = 0; i < 60; ++i) sample();
        const bool visible = panel.Visible();
        panel.Close();
        for (int i = 0; i < 45; ++i) sample();
        Log("live-tray", "openMs=" + std::to_string(elapsed) + " count=" + std::to_string(count) +
            " stable=" + std::to_string(stable) + " visible=" + std::to_string(visible));
        if (!count || failed || !visible || !stable) return false;
    }
    return true;
}

bool PinnedTraySource::Check() {
    using namespace pinned_checks;
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    bool passed = true;
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json entry = Json::Object();
        entry.Set("name", Json::Of(std::wstring(name)));
        entry.Set("passed", Json::Of(ok));
        checks.Push(std::move(entry));
        passed = passed && ok;
    };
    wchar_t executable[MAX_PATH]{};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    const auto fallback = tray_detail::IconFromExecutable(executable);
    record(L"Missing overflow capture can use visible executable pixels",
           fallback.width && fallback.height && std::any_of(fallback.pixels.begin(), fallback.pixels.end(),
               [](uint32_t pixel) { return (pixel >> 24) >= 16; }));
    return ExerciseClassicTray(passed, checks, record);
}
}
