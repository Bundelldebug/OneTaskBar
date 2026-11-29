#include "gfx/FrameClock.h"

#include <windows.h>

#include <algorithm>

#include "gfx/FramePacer.h"

namespace otb {

FrameClock& FrameClock::Instance() {
    static FrameClock clock;
    return clock;
}

void FrameClock::Run(const void* key, Step step) {
    for (auto& entry : steps) {
        if (entry.key == key) {
            entry.step = std::move(step);
            return;
        }
    }
    if (steps.empty()) last = 0;
    steps.push_back({key, std::move(step)});
}

void FrameClock::Stop(const void* key) {
    steps.erase(std::remove_if(steps.begin(), steps.end(), [key](const Entry& e) { return e.key == key; }), steps.end());
}

bool FrameClock::Early() const {
    if (!limited || last == 0) return false;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // A little under 1/60 s, so a 60 Hz display never skips and a 120 Hz one takes every other frame.
    return double(now.QuadPart - last) / double(frequency.QuadPart) < 1.0 / 66;
}

void FrameClock::Tick() {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // The first frame of a fresh animation advances one nominal frame, not the time spent setting it up.
    double seconds = last == 0 ? 1.0 / 120 : double(now.QuadPart - last) / double(frequency.QuadPart);
    last = now.QuadPart;
    seconds = std::min(seconds, 0.1);
    ++frames;
    // Steps may start or stop other steps, so run over a copy of the keys.
    auto current = steps;
    for (auto& entry : current) {
        if (!entry.step(seconds)) Stop(entry.key);
    }
}

int RunMessageLoop() {
    MSG message;
    for (;;) {
        auto& clock = FrameClock::Instance();
        if (!clock.Active()) {
            // At rest: sleep until a message arrives.
            BOOL got = GetMessageW(&message, nullptr, 0, 0);
            if (got <= 0) return got == 0 ? int(message.wParam) : 1;
            TranslateMessage(&message);
            DispatchMessageW(&message);
            continue;
        }
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return int(message.wParam);
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        clock.Tick();
        // Wait for the next frame so drawing follows the display's own rate instead of spinning a core.
        FramePacer::Instance().Wait();
        while (clock.Early()) FramePacer::Instance().Wait();
    }
}

}  // namespace otb
