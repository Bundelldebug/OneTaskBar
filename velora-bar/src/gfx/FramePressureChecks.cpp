#include "gfx/FramePressureChecks.h"
#include "gfx/FrameClock.h"
#include "core/Json.h"
#include "core/Log.h"

#include <windows.h>
#include <filesystem>
#include <fstream>

namespace otb {
namespace {
constexpr UINT kWork = WM_APP + 1;

struct Burst {
    ULONGLONG began = 0;
    unsigned messages = 0, frames = 0;
    ULONGLONG firstFrame = 0;
    bool finished = false;
};

LRESULT CALLBACK BusyWindow(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message != kWork)
        return DefWindowProcW(window, message, w, l);
    auto& burst = *reinterpret_cast<Burst*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    ++burst.messages;
    // One outstanding message, continuously refilled. Even the old loop terminates after the burst.
    Sleep(1);
    if (GetTickCount64() - burst.began < 600 && PostMessageW(window, kWork, 0, 0))
        return 0;
    burst.finished = true;
    PostQuitMessage(0);
    return 0;
}
}

bool CheckFramePressure() {
    auto& clock = FrameClock::Instance();
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) || clock.Active())
        return false;
    WNDCLASSW type{};
    type.lpfnWndProc = BusyWindow;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.FramePressureFixture";
    RegisterClassW(&type);
    HWND window = CreateWindowW(type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    if (!window)
        return false;
    Burst burst;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&burst));
    clock.Run(&burst, [&](double) {
        if (burst.finished)
            return false;
        if (!burst.frames++)
            burst.firstFrame = GetTickCount64() - burst.began;
        return true;
    });
    burst.began = GetTickCount64();
    const bool ended = PostMessageW(window, kWork, 0, 0) && RunMessageLoop() == 0;
    clock.Stop(&burst);
    DestroyWindow(window);
    const bool passed = ended && burst.finished && burst.messages >= 4 && burst.frames >= 3 &&
                        burst.firstFrame < 200 && !clock.Active();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("messages", Json::Of(double(burst.messages)));
    report.Set("framesDuringBurst", Json::Of(double(burst.frames)));
    report.Set("firstFrameMs", Json::Of(burst.frames ? double(burst.firstFrame) : -1.0));
    report.Set("elapsedMs", Json::Of(double(GetTickCount64() - burst.began)));
    std::ofstream(std::filesystem::path(DataFolder()) / L"frame-pressure.json", std::ios::binary) << report.Serialize();
    return passed;
}
}
