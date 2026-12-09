#include "launcher/SearchPanel.h"

#include <algorithm>
#include <cmath>

#include "PanelProbe.h"
#include "activity/OrielActivities.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
bool SearchPanel::CheckCompanionPalette(std::string& report, const std::wstring& folder) {
    // Isolated native fixture only. Never open windows or write history/settings in a regular session.
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto check = [&](bool pass, const char* name) {
        report += std::string(pass ? "PASS " : "FAIL ") + name + "\n";
        ok = ok && pass;
    };
    auto pump = [](int ms) {
        const auto end = GetTickCount64() + ms;
        do {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
            Sleep(4);
        } while (GetTickCount64() < end);
    };
    Json saved;
    if (!data::Load(L"settings.json", saved)) return false;
    Json fixture = saved;
    fixture.Set("CompanionTopBar", Json::Of(true));
    fixture.Set("Animations", Json::Of(true));
    if (!data::Save(L"settings.json", fixture)) return false;
    style::Reload();
    {
        SearchPanel panel;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(style::DockMonitor(), &info);
        const LONG half = (info.rcMonitor.left + info.rcMonitor.right) / 2;
        const RECT source{half - 84, info.rcMonitor.top + 7, half + 84, info.rcMonitor.top + 33};
        RECT origin{};
        panel.companionBounds = [&origin] { return origin; };
        panel.openWithoutFocus = true;
        KeepOnDeactivate(true);
        panel.OpenWith(L"");
        pump(700);
        const auto dockField = panel.fieldBox;
        const auto dockWidth = panel.width;
        const auto dockHeight = panel.height;
        const auto dockItems = panel.items.size();
        check(!panel.FromCompanionHome() && panel.field.Focused() && dockField.top > dockHeight / 2,
              "ordinary search keeps the standard field and text focus");
        panel.HideNow();
        origin = source;
        panel.openWithoutFocus = true;
        panel.OpenWith(L"");
        RECT seed{};
        const bool seeded = panel.VisibleFootprint(seed);
        pump(700);
        RECT rest{};
        check(panel.FromCompanionHome() && panel.VisibleFootprint(rest) && std::abs(rest.top - source.top) < 3 &&
              std::abs(rest.left + rest.right - 2 * half) < 5,
              "Home search opens on the capsule seam");
        check(seeded && seed.right - seed.left < rest.right - rest.left && seed.bottom - seed.top < rest.bottom - rest.top,
              "the Home capsule expands into the search panel");
        check(panel.width == dockWidth && panel.height == dockHeight && panel.items.size() == dockItems &&
              panel.fieldBox.left == dockField.left && panel.fieldBox.top == dockField.top && panel.field.Focused(),
              "the same search layout and seeded focus are used from Home and dock");
        panel.field.SetText(L"18% of 240");
        pump(500);
        check(panel.command.type == search::Command::Sum && std::abs(panel.command.value - 43.2) < .001 &&
              panel.navigation.size() == 2 && !panel.fileCancel, "percentage yields the answer plus the real web fallback, without a file scan");
        RECT ink{};
        auto capture = [&](const wchar_t* name) {
            if (!panel.VisibleFootprint(ink)) return false;
            // Capture only our panel's inner footprint, not the overshoot guard or surrounding desktop.
            InflateRect(&ink, -int(std::ceil(17 * panel.surface.Scale())), -int(std::ceil(8 * panel.surface.Scale())));
            MapWindowPoints(HWND_DESKTOP, panel.Handle(), reinterpret_cast<POINT*>(&ink), 2);
            return SaveProbePart(panel.Handle(), ink, folder + name);
        };
        check(capture(L"\\native-companion-calculator.png"), "captures the settled calculator in the shared search panel");
        panel.field.SetText(L"timer 10 min");
        pump(420);
        const float content = panel.height;
        check(panel.command.type == search::Command::Timer && panel.navigation.size() == 2 &&
              content <= dockHeight && panel.fieldBox.top > content / 2, "ten-minute command keeps the standard search field layout");
        check(capture(L"\\native-companion-timer.png"), "captures the countdown action before handoff");
        LRESULT result{};
        panel.Extra(WM_KEYDOWN, VK_RETURN, 0, result);
        activity::Item item;
        check(activity::oriel::CurrentCountdown(item) && item.running && item.total == 600 && item.seconds > 595,
              "Enter starts the real ten-minute activity once, not just a visual label");
        pump(650);
        check(!IsWindowVisible(panel.Handle()) && !FrameClock::Instance().Running(&panel.heightMotion),
              "timer handoff returns the search surface to the bar and retires the resize clock");
        activity::oriel::StopCountdown();
        panel.HideNow();
        KeepOnDeactivate(false);
    }
    data::Save(L"settings.json", saved.IsNull() ? Json::Object() : saved);
    style::Reload();
    return ok;
}
}  // namespace otb
