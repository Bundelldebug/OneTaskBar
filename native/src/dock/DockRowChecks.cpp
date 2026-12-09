#include "dock/Dock.h"

#include <filesystem>
#include <cmath>
#include <fstream>
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
bool Dock::CheckRowMotion() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array(), original;
    data::Load(L"settings.json", original);
    auto settings = original;
    settings.Set("DexDesktop", Json::Of(false));
    settings.Set("DockEdge", Json::Of(3.0));
    settings.Set("DockAlignLeft", Json::Of(false));
    settings.Set("Animations", Json::Of(true));
    data::Save(L"settings.json", settings);
    style::Reload();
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
            Sleep(3);
        } while (GetTickCount64() < end);
    };
    auto rect = [](HWND window) { RECT box{}; GetWindowRect(window, &box); return box; };
    {
        Dock dock(false);
        // The fixture owns its requested row bounds; live shell refresh must not retarget them while it measures motion.
        DeregisterShellHookWindow(dock.apps.Handle());
        MSG pending{};
        while (PeekMessageW(&pending, dock.apps.Handle(), dock.shellHook, dock.shellHook, PM_REMOVE)) {}
        while (PeekMessageW(&pending, dock.apps.Handle(), WM_APP + 41, WM_APP + 41, PM_REMOVE)) {}
        dock.SetAutoHide(false);
        const auto base = rect(dock.apps.Handle());
        const auto button = rect(dock.start.Handle());
        RECT longer = base, movedButton = button;
        longer.left -= 60;
        longer.right += 60;
        OffsetRect(&movedButton, -60, 0);
        dock.MoveRow(longer, movedButton, false);
        const auto requested = rect(dock.apps.Handle());
        check(L"Length change begins from current geometry", EqualRect(&base, &requested));
        pump(90);
        const auto during = rect(dock.apps.Handle());
        check(L"Width grows through actual intermediate window bounds", during.right - during.left > base.right - base.left && during.right - during.left < longer.right - longer.left);
        check(L"Rounded plate follows visible width", std::abs(dock.rowExtent * dock.apps.Scale() - (during.right - during.left)) < 1);
        const auto duringButton = rect(dock.start.Handle());
        check(L"Start button moves with leading edge", during.left - duringButton.right == base.left - button.right);
        SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-row-growing.png");
        RECT shorter = base, shorterButton = button;
        shorter.left += 30;
        shorter.right -= 30;
        OffsetRect(&shorterButton, 30, 0);
        dock.MoveRow(shorter, shorterButton, false);
        const auto reversed = rect(dock.apps.Handle());
        check(L"Interrupted resize keeps current position", EqualRect(&during, &reversed));
        pump(900);
        const auto settled = rect(dock.apps.Handle());
        check(L"Reverse resize settles at exact target", EqualRect(&shorter, &settled));
        check(L"Settled resize retires its frame callback", !FrameClock::Instance().Running(&dock.rowKey));
        SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-row-settled.png");
        dock.MoveRow(shorter, shorterButton, false);
        check(L"Unchanged layout does not restart animation", !FrameClock::Instance().Running(&dock.rowKey));
        dock.MoveRow(longer, movedButton, false);
        pump(50);
        dock.Conceal(true, false);
        check(L"Conceal settles and releases animation", !FrameClock::Instance().Running(&dock.rowKey));
        dock.Conceal(false, false);
        RECT newPlane = shorter, planeButton = shorterButton;
        OffsetRect(&newPlane, 0, -80);
        OffsetRect(&planeButton, 0, -80);
        dock.MoveRow(newPlane, planeButton, false);
        const auto plane = rect(dock.apps.Handle());
        check(L"Different edge plane settles without cross-screen motion", EqualRect(&newPlane, &plane) && !FrameClock::Instance().Running(&dock.rowKey));
        // Left-aligned rows keep their start and leading edge fixed as the tail grows.
        longer = newPlane;
        longer.right += 100;
        dock.MoveRow(longer, planeButton, false);
        pump(90);
        const auto left = rect(dock.apps.Handle()), leftButton = rect(dock.start.Handle());
        check(L"Left-aligned leading edge stays fixed", left.left == newPlane.left && EqualRect(&leftButton, &planeButton));
        pump(900);
        // Exercise a synthetic app token without opening an app, or reading any user activity.
        if (!dock.items.empty()) {
            const auto k = dock.items.front().pin.key;
            auto failed = std::make_shared<std::atomic_bool>(false);
            dock.launching[k] = {GetTickCount64(), failed};
            dock.DrawApps();
            check(L"A pending dock launch starts the loading underline", dock.loadingTimer);
            failed->store(true);
            dock.DrawApps();
            check(L"Failed launches leave no stale underline or animation timer", !dock.launching.count(k) && !dock.loadingTimer);
            dock.launching[k] = {GetTickCount64()-6100, std::make_shared<std::atomic_bool>(false)};
            dock.DrawApps();
            check(L"Timed-out launches are retired without another press", !dock.launching.count(k));
        } else check(L"Dock fixture has a loading indicator target", false);

        // Only our own fixture HWNDs are ever asked to close.
        auto fixture = [](const wchar_t* name) {
            HWND h = CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE, L"STATIC", name,
                                      WS_POPUP|WS_CAPTION|WS_VISIBLE, 40, 48, 220, 125, nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            return h;
        };
        HWND one = fixture(L"One TaskBar preview test A"), two = fixture(L"One TaskBar preview test B"), three = fixture(L"One TaskBar preview test C");
        check(L"Three owned preview sources created", one && two && three);
        if (one && !dock.items.empty()) {
            auto& windows = dock.items.front().windows;
            windows.push_back(one);
            SetWindowTextW(one, L"(7) One TaskBar fixture");
            dock.DrawApps();
            check(L"An unchanged badge and progress snapshot needs no redraw", !dock.AppSignalsChanged());
            SetWindowTextW(one, L"(8) One TaskBar fixture");
            check(L"A changed title badge wakes the app row", dock.AppSignalsChanged());
            dock.DrawApps();
            check(L"Badge redraw stores the newly painted snapshot", !dock.AppSignalsChanged());
            windows.pop_back();
            dock.DrawApps();
        }
        if (one && two && three) {
            auto& p = dock.previews;
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(MonitorFromWindow(dock.apps.Handle(),MONITOR_DEFAULTTONEAREST),&info);
            LONG cx = (info.rcWork.left + info.rcWork.right)/2;
            RECT a{cx-150,info.rcWork.bottom-50,cx-100,info.rcWork.bottom-10}, b=a;
            OffsetRect(&b,155,0);
            p.ShowNow(L"A",L"App A",{one},a);
            pump(650);
            RECT oldRect = rect(p.Handle());
            p.Enter(L"B",L"App B",{two,three},b);
            check(L"Neighbour hover reuses the open popup without hover delay", p.Visible() && p.drawnName == L"App B" && p.progress < 1 && !p.ghosts.empty());
            pump(65);
            check(L"Incoming and outgoing apps overlap with intermediate opacity", p.progress > 0 && p.progress < 1 && !p.tiles.empty() && p.tiles[0].alpha > 0 && !p.ghosts.empty() && p.ghosts[0].alpha > 0);
            const auto clipped = [&](const auto& list) {
                for (const auto& tile : list)
                    if (tile.lastOpacity && (tile.lastImage.left < 0 || tile.lastImage.right > std::lround(p.width * p.surface.Scale()))) return false;
                return true;
            };
            check(L"Incoming and outgoing DWM content stay inside the moving glass plate", clipped(p.tiles) && clipped(p.ghosts));
            SaveProbeWindow(p.Handle(), DataFolder()+L"\\dock-preview-switch.png");
            p.Enter(L"A",L"App A",{one},a);
            pump(400);
            RECT newRect = rect(p.Handle());
            check(L"Interrupted transition returns to exact original anchor", EqualRect(&oldRect,&newRect) && p.progress == 1 && p.ghosts.empty() && !FrameClock::Instance().Running(&p.morphKey));
            p.Enter(L"B",L"App B",{two,three},b);
            pump(400);
            check(L"DWM thumbnails registered for owned sources", p.tiles.size()==2 && p.tiles[0].thumbnail && p.tiles[1].thumbnail);
            if(p.tiles.size()==2){
                const auto oldLeft = p.tiles[1].box.left;
                p.BeginClose(two);
                pump(42);
                check(L"Closing thumbnail fades before sending close", p.closeFade > 0 && p.closeFade < 1 && IsWindow(two));
                SaveProbeWindow(p.Handle(),DataFolder()+L"\\dock-preview-close.png");
                pump(750);
                check(L"Closed thumbnail removed and surviving tile reflows", !IsWindow(two) && p.tiles.size()==1 && p.tiles[0].source==three && p.tiles[0].box.left<oldLeft && p.Visible());
                p.BeginClose(three);
                pump(700);
                check(L"Last thumbnail fades out and leaves no popup or callback", !IsWindow(three) && !p.Visible() && !FrameClock::Instance().Running(&p.leaveKey));
            }
            p.Close();
        }
        for(HWND h : {one,two,three}) if(IsWindow(h)) DestroyWindow(h);
        data::SetPreference("Animations", false);
        style::Reload();
        dock.MoveRow(newPlane, planeButton, false);
        const auto disabled = rect(dock.apps.Handle());
        check(L"Disabled motion settles immediately", EqualRect(&newPlane, &disabled) && !FrameClock::Instance().Running(&dock.rowKey));
    }
    data::Save(L"settings.json", original);
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dock-row-motion.json") << report.Serialize();
    return passed;
}
}  // namespace otb
