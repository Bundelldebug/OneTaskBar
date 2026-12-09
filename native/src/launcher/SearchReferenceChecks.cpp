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
        panel.companionBounds = [source] { return source; };
        panel.openWithoutFocus = true;
        KeepOnDeactivate(true);
        panel.OpenWith(L"");
        pump(650);
        RECT rest{};
        check(panel.CompanionSearch() && panel.VisibleFootprint(rest) && std::abs(rest.top - source.top) < 3 &&
              std::abs(rest.left + rest.right - 2 * half) < 5 && panel.fieldBox.top < 10,
              "companion finder opens on the actual top seam with its input above results");
        panel.field.SetText(L"18% of 240");
        pump(500);
        check(panel.command.type == search::Command::Sum && std::abs(panel.command.value - 43.2) < .001 &&
              panel.navigation.size() == 2 && !panel.fileCancel, "percentage yields the answer plus the real web fallback, without a file scan");
        RECT ink{};
        auto capture = [&](const wchar_t* name) {
            if (!panel.VisibleFootprint(ink)) return false;
            // Only the opaque middle of our own card, not the transparent overshoot guard or surrounding desktop.
            InflateRect(&ink, -int(std::ceil(17 * panel.surface.Scale())), -int(std::ceil(8 * panel.surface.Scale())));
            MapWindowPoints(HWND_DESKTOP, panel.Handle(), reinterpret_cast<POINT*>(&ink), 2);
            return SaveProbePart(panel.Handle(), ink, folder + name);
        };
        check(capture(L"\\native-companion-calculator.png"), "captures the settled reference calculator");
        panel.field.SetText(L"timer 10 min");
        pump(420);
        const float content = panel.height;
        check(panel.command.type == search::Command::Timer && panel.navigation.size() == 2 &&
              content < 210 && panel.fieldBox.bottom < content, "ten-minute command remains a compact two-row palette");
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
