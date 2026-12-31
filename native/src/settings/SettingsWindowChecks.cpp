#include "settings/SettingsWindow.h"
#include "settings/SettingsPaint.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "ui/Loc.h"
#include "PanelProbe.h"
#include "core/Log.h"

#include <filesystem>
#include <fstream>

namespace otb {
namespace {
void PumpWindow(DWORD duration) {
    ULONGLONG until = GetTickCount64() + duration;
    while (GetTickCount64() < until) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
}

static bool CheckLowerWidgetVisibility(auto& prefs, auto& changed, auto& page) {
    const auto title = loc::Say(L"하단바 위젯 표시", L"Show lower bar widgets", L"下部バーのウィジェットを表示", L"显示底栏小组件");
    const auto* visibility = static_cast<const settings::Block*>(nullptr);
    const auto* weather = static_cast<const settings::Block*>(nullptr);
    const auto* system = static_cast<const settings::Block*>(nullptr);
    const auto* focus = static_cast<const settings::Block*>(nullptr);
    bool hint = false;
    for (const auto& row : page->blocks) {
        if (row.kind == settings::Kind::Note) hint = true;
        if (row.kind != settings::Kind::Toggle) continue;
        if (row.title == title) visibility = &row;
        if (row.title == L"날씨") weather = &row;
        if (row.title == L"CPU와 메모리") system = &row;
        if (row.title == L"집중") focus = &row;
    }
    if (!visibility || !weather || !system || !focus || !hint ||
        !visibility->get || !visibility->set || visibility->get() != 1) return false;
    visibility->set(0);
    if (visibility->get() != 0 || prefs.Text("BarWidgets") != L"weather,system,focus" ||
        changed.size() != 1 || changed.back() != "ShowLowerBarWidgets") return false;

    // Mimic a dock reorder while the settings model still holds the old order.
    if (!data::EditPreferences([](Json& j) { j.Set("BarWidgets", Json::Of(std::wstring(L"focus,system,weather"))); })) return false;
    if ((weather->enabled && !weather->enabled()) || (weather->visible && !weather->visible()) ||
        !weather->set || !system->set || !focus->set) return false;
    weather->set(0);
    if (prefs.Text("BarWidgets") != L"focus,system" || visibility->get() != 0) return false;
    system->set(0);
    focus->set(0);
    // Explicit zero selected must not restore defaults on the next read, and the switch does not alter the upper bar.
    visibility->set(1);
    return prefs.Has("BarWidgets") && prefs.Snapshot()["BarWidgets"].Type() == Json::Kind::String &&
           prefs.Text("BarWidgets").empty() && !weather->get() && !system->get() && !focus->get() &&
           visibility->get() == 1 && prefs.Text("TopBarWidgets") == L"weather,uptime" &&
           changed.size() == 5 && changed.back() == "ShowLowerBarWidgets";
}

bool CheckLowerWidgetPreferences(const Json& base) {
    auto fixture = base;
    fixture.Remove("ShowLowerBarWidgets");
    fixture.Set("BarWidgets", Json::Of(std::wstring(L"weather,system,focus")));
    fixture.Set("TopBarWidgets", Json::Of(std::wstring(L"weather,uptime")));
    if (!data::Save(L"settings.json", fixture)) return false;
    settings::Prefs prefs;
    prefs.Load();
    std::vector<std::string> changed;
    settings::Host host;
    host.changed = [&changed](const std::string& key) { changed.push_back(key); };
    const auto pages = settings::BuildSections({&prefs, &host, [](const std::wstring&) {}, [] {}, [] { return HWND{}; }});
    const auto* page = static_cast<const settings::Section*>(nullptr);
    for (const auto& candidate : pages)
        if (candidate.name == L"작업표시줄 위젯" && candidate.parent >= 0) page = &candidate;
    if (!page || pages[size_t(page->parent)].name != L"작업표시줄") return false;
    const int layout = pages[size_t(page->parent)].parent;
    if (layout < 0 || pages[size_t(layout)].name != L"화면 구성") return false;
    return CheckLowerWidgetVisibility(prefs, changed, page);
}

unsigned long long CpuTime() {
    FILETIME creation, exit, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user))
        return 0;
    ULARGE_INTEGER k{}, u{};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    return k.QuadPart + u.QuadPart;
}
}

void SettingsWindow::CaptureSettingsScene(bool& passed, auto& scenes, auto& window, int& page) {
    for (bool cache : {false, true}) {
        window.paintCacheEnabled = cache;
        bool valid = window.ProbePage(page, 0);
        for (int warm = 0; warm < 3; ++warm)
            window.Render();
        LARGE_INTEGER frequency, begin, end;
        QueryPerformanceFrequency(&frequency);
        settings::PaintStats statistics;
        settings::MeasurePaint(&statistics);
        auto cpuBefore = CpuTime();
        QueryPerformanceCounter(&begin);
        constexpr int frames = 40;
        for (int frame = 0; frame < frames; ++frame)
            window.Render();
        QueryPerformanceCounter(&end);
        auto cpuAfter = CpuTime();
        settings::MeasurePaint(nullptr);
        double milliseconds = double(end.QuadPart - begin.QuadPart) * 1000 / frequency.QuadPart / frames;
        Json scene = Json::Object();
        scene.Set("page", Json::Of(double(page)));
        scene.Set("cacheEnabled", Json::Of(cache));
        scene.Set("frames", Json::Of(double(frames)));
        scene.Set("millisecondsPerRender", Json::Of(milliseconds));
        scene.Set("uiThreadCpuMillisecondsPerRender", Json::Of(double(cpuAfter - cpuBefore) / 10000 / frames));
        scene.Set("helperLayoutCallsPerRender", Json::Of(double(statistics.layouts) / frames));
        scene.Set("helperBrushCallsPerRender", Json::Of(double(statistics.brushes) / frames));
        scene.Set("cachedTextLayouts", Json::Of(double(window.paintCache.LayoutCount())));
        scene.Set("cachedSolidBrushes", Json::Of(double(window.paintCache.BrushCount())));
        scene.Set("passed", Json::Of(valid));
        scenes.Push(std::move(scene));
        passed = valid && passed;
        PumpWindow(80);
        SaveProbeWindow(window.Handle(), DataFolder() + L"\\settings-scene-" + std::to_wstring(page) + (cache ? L"-cache.png" : L"-uncached.png"));
    }
}

void SettingsWindow::CheckRetainedLayout(bool& passed, auto& scenes, bool& cacheBounded, bool& hiddenReleased) {
    SettingsWindow window;
    window.action = [](const std::string&, int) { return std::wstring(); };
    window.state = [](const std::string&) { return false; };
    window.Open();
    SetWindowPos(window.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    PumpWindow(180);
    FrameClock::Instance().Stop(&window);
    window.running = false;
    for (int page : {0, 7}) {
        CaptureSettingsScene(passed, scenes, window, page);
    }
    {
        settings::TextStyle text{13, 200, 30, 0, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, false, false, true};
        auto retained = window.paintCache.Layout(L"Retained layout", text);
        window.surface.Draw([&](ID2D1DeviceContext* context) {
            settings::PaintScope painting(window.paintCache, context);
            for (int index = 0; index < 300; ++index) {
                window.paintCache.Layout(L"Cache check " + std::to_wstring(index), text);
                settings::PaintBrush(context, D2D1::ColorF(float(index) / 300, .4f, .7f));
            }
        });
        DWRITE_TEXT_METRICS metrics{};
        cacheBounded = window.paintCache.LayoutCount() <= 256 && window.paintCache.BrushCount() <= 64 &&
                       retained && SUCCEEDED(retained->GetMetrics(&metrics));
        passed = cacheBounded && passed;
        window.Render();
    }
    window.Hide();
    window.Say(L"Late fixture status after hide");
    hiddenReleased = window.paintCache.LayoutCount() == 0 && window.paintCache.BrushCount() == 0 &&
                     !FrameClock::Instance().Running(&window);
    passed = hiddenReleased && passed;
}

bool SettingsWindow::CheckSeparateWindow(auto& check) {
    SettingsWindow window;
    window.action = [](const std::string&, int) { return std::wstring(); };
    window.state = [](const std::string&) { return false; };
    int notifications = 0;
    window.visibilityChanged = [&notifications] { ++notifications; };
    window.Open();
    PumpWindow(220);
    const HWND hwnd = window.Handle();
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const LONG_PTR winStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const bool hasStyles = (exStyle & WS_EX_APPWINDOW) != 0 && (exStyle & WS_EX_TOOLWINDOW) == 0 &&
                           (winStyle & WS_MINIMIZEBOX) != 0 && (winStyle & WS_SYSMENU) != 0 &&
                           (winStyle & WS_CAPTION) == 0;
    auto listed = [hwnd] {
        for (const auto& entry : ListAppWindows(true))
            if (entry.handle == hwnd) return true;
        return false;
    };
    const bool shownInList = listed();
    const auto minBox = window.MinimizeRect();
    const float scale = window.surface.Scale();
    const LPARAM minPoint = MAKELPARAM(int((minBox.left + minBox.right) * .5f * scale), int((minBox.top + minBox.bottom) * .5f * scale));
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, minPoint);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, minPoint);
    PumpWindow(220);
    const bool minimized = IsIconic(hwnd) != FALSE;
    const bool clockStopped = !FrameClock::Instance().Running(&window);
    window.Open();
    PumpWindow(220);
    const bool restored = !IsIconic(hwnd) && IsWindowVisible(hwnd) != FALSE;
    window.Hide();
    PumpWindow(120);
    const bool hiddenFromList = !listed();
    Log("settings-test", "separateWindow styles=" + std::to_string(hasStyles) + " ex=" + std::to_string(exStyle) + " win=" + std::to_string(winStyle) +
        " listed=" + std::to_string(shownInList) + " min=" + std::to_string(minimized) + " clockStop=" + std::to_string(clockStopped) +
        " restored=" + std::to_string(restored) + " hidden=" + std::to_string(hiddenFromList) + " notify=" + std::to_string(notifications));
    return check(hasStyles && shownInList && minimized && clockStopped && restored && hiddenFromList && notifications >= 3);
}

bool SettingsWindow::CheckWindow() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("Animations", Json::Of(false));
    const bool lowerWidgetPreferencesPassed = CheckLowerWidgetPreferences(fixture);
    bool passed = data::Save(L"settings.json", fixture) && lowerWidgetPreferencesPassed;
    style::Reload();
    Json scenes = Json::Array();
    bool cacheBounded = false, hiddenReleased = false;
    {
        CheckRetainedLayout(passed, scenes, cacheBounded, hiddenReleased);
    }
    bool restored = data::Save(L"settings.json", original) &&
                    Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize();
    style::Reload();
    passed = passed && restored;
    bool motionPassed = CheckMotion();
    passed = passed && motionPassed;
    bool separateWindowPassed = false;
    {
        auto record = [&](bool ok) {
            passed = passed && ok;
            return ok;
        };
        separateWindowPassed = CheckSeparateWindow(record);
    }
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("restored", Json::Of(restored));
    report.Set("cacheBoundsAndRetainedLayoutPassed", Json::Of(cacheBounded));
    report.Set("hiddenResourcesReleased", Json::Of(hiddenReleased));
    report.Set("motionPassed", Json::Of(motionPassed));
    report.Set("lowerWidgetPreferencesPassed", Json::Of(lowerWidgetPreferencesPassed));
    report.Set("separateWindowPassed", Json::Of(separateWindowPassed));
    report.Set("scenes", std::move(scenes));
    report.Set("scope", Json::Of(std::wstring(L"Warm settings-window render submission; own process/UI thread; no global input or forced collection; helper counters do not include other drawing modules")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"settings-performance.json", std::ios::binary) << report.Serialize();
    Log("settings-test", passed ? "PASS" : "FAIL");
    return passed;
}

}  // namespace otb
