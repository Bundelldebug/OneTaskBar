// --compositor-bench: what moving something small costs this process and the desktop compositor (dwm) in each way it can
// be done: a part drawn again, a visual's offset set, or an animation the compositor runs by itself. No input, own window.
#include <winternl.h>

#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "core/Log.h"
#include "core/ProcessorTicks.h"
#include "gfx/Animations.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "gfx/WaveBench.h"

namespace otb {
namespace {
// Cycles used so far by this process and by dwm.exe.
void Cycles(double& own, double& dwm) {
    static const auto query = reinterpret_cast<NTSTATUS(NTAPI*)(int, void*, ULONG, ULONG*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    std::vector<unsigned char> data(4 << 20);
    ULONG size = 0;
    own = dwm = 0;
    if (!query || query(5, data.data(), ULONG(data.size()), &size) < 0) return;
    for (const unsigned char* at = data.data();;) {
        const ULONG next = *reinterpret_cast<const ULONG*>(at);
        const auto* name = reinterpret_cast<const UNICODE_STRING*>(at + 56);
        const auto id = *reinterpret_cast<const ULONG_PTR*>(at + 80);
        const double cycles = double(*reinterpret_cast<const ULONGLONG*>(at + 24));
        if (id == GetCurrentProcessId()) own = cycles;
        if (name->Buffer && std::wstring(name->Buffer, name->Length / 2) == L"dwm.exe") dwm += cycles;
        if (!next) break;
        at += next;
    }
}
}  // namespace

void RunCompositorBench() {
    Surface window(L"bench", true);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    const float s = window.Scale();
    window.Place(info.rcWork.left + 60, info.rcWork.top + 60, int(300 * s), int(44 * s));
    const auto fill = [](float x) {
        return [x](ID2D1DeviceContext* context) {
            Com<ID2D1SolidColorBrush> brush;
            context->CreateSolidColorBrush(D2D1::ColorF(.3f, .6f, 1), brush.Put());
            context->FillRectangle(D2D1::RectF(x, 38, x + 60, 44), brush.Get());
        };
    };
    window.Draw(fill(20));
    window.Show();
    const auto run = [&](const char* name, double each, const std::function<void(double)>& step) {
        RunMessagesFor(400);
        double own = 0, dwm = 0, own2 = 0, dwm2 = 0;
        LARGE_INTEGER a{}, b{}, frequency{};
        QueryPerformanceFrequency(&frequency);
        Cycles(own, dwm);
        const auto ticks = ProcessorTicks();
        QueryPerformanceCounter(&a);
        int pictures = 0;
        for (;;) {
            QueryPerformanceCounter(&b);
            const double at = double(b.QuadPart - a.QuadPart) / double(frequency.QuadPart);
            if (at >= 5) break;
            if (step) {
                step(at);
                ++pictures;
            }
            RunMessagesFor(unsigned(each * 1000));
        }
        const double whole = double(ProcessorTicks() - ticks);
        Cycles(own2, dwm2);
        char text[200];
        std::snprintf(text, sizeof(text), "%-34s own %.2f %%  dwm %.2f %%  (%d pictures in 5 s)", name, 100 * (own2 - own) / whole, 100 * (dwm2 - dwm) / whole, pictures);
        Log("bench", text);
    };
    const auto place = [](double at) { return float(20 + 100 + 100 * std::sin(at * 2)); };
    run("nothing", .045, nullptr);
    run("whole picture, 22 a second", .045, [&](double at) { window.Draw(fill(place(at))); });
    run("strip, 22 a second", .045, [&](double at) { window.DrawPart(D2D1::RectF(0, 37, 300, 44), fill(place(at))); });
    run("strip, 38 a second", .026, [&](double at) { window.DrawPart(D2D1::RectF(0, 37, 300, 44), fill(place(at))); });
    run("offset, 22 a second", .045, [&](double at) { window.SetContentMotion(1, 1, 0, 0, float(std::sin(at * 2) * 5)); });
    run("offset, 60 a second", .016, [&](double at) { window.SetContentMotion(1, 1, 0, 0, float(std::sin(at * 2) * 5)); });
    window.SlideContent(0, 40, 2);
    run("compositor's own, smooth", .5, nullptr);
    window.SlideContent(0, 40, 2, 44);
    run("compositor's own, 22 steps a second", .5, nullptr);
    window.SlideContent(0, 0, 0);
    run("nothing again", .045, nullptr);
}
}  // namespace otb
