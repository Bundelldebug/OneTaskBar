#include "settings/SettingsWindow.h"
#include "settings/SettingsPaint.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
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
        Sleep(4);
    }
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

bool SettingsWindow::CheckWindow() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("Animations", Json::Of(false));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json scenes = Json::Array();
    bool cacheBounded = false, hiddenReleased = false;
    {
        SettingsWindow window;
        window.action = [](const std::string&, int) { return std::wstring(); };
        window.state = [](const std::string&) { return false; };
        window.Open();
        SetWindowPos(window.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        PumpWindow(180);
        FrameClock::Instance().Stop(&window);
        window.running = false;
        for (int page : {0, 7}) {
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
    bool restored = data::Save(L"settings.json", original) &&
                    Json::ReadFile(LegacyDataFolder() + L"\\settings.json").Serialize() == original.Serialize();
    style::Reload();
    passed = passed && restored;
    bool motionPassed = CheckMotion();
    passed = passed && motionPassed;
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("restored", Json::Of(restored));
    report.Set("cacheBoundsAndRetainedLayoutPassed", Json::Of(cacheBounded));
    report.Set("hiddenResourcesReleased", Json::Of(hiddenReleased));
    report.Set("motionPassed", Json::Of(motionPassed));
    report.Set("scenes", std::move(scenes));
    report.Set("scope", Json::Of(std::wstring(L"Warm settings-window render submission; own process/UI thread; no global input or forced collection; helper counters do not include other drawing modules")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"settings-performance.json", std::ios::binary) << report.Serialize();
    Log("settings-test", passed ? "PASS" : "FAIL");
    return passed;
}

}  // namespace otb
