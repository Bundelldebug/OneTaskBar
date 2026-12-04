#include "dock/Dock.h"

#include <filesystem>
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
