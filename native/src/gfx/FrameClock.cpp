#include "gfx/FrameClock.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "core/Log.h"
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
            entry.serial = ++serials;
            return;
        }
    }
    if (steps.empty()) last = 0;
    steps.push_back({key, std::move(step), ++serials});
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

namespace {
double RealSeconds() {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return double(now.QuadPart) / double(frequency.QuadPart);
}
}  // namespace

void FrameClock::SetPace(double value) {
    value = std::clamp(value, .25, 4.0);
    if (value == pace) return;
    double real = RealSeconds();
    if (realBase >= 0) pacedBase += (real - realBase) * pace;
    realBase = real;
    pace = value;
}

double FrameClock::Paced() {
    auto& clock = Instance();
    double real = RealSeconds();
    if (clock.realBase < 0) {
        clock.realBase = real;
        clock.pacedBase = real;
    }
    return clock.pacedBase + (real - clock.realBase) * clock.pace;
}

void FrameClock::Tick() {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // The first frame of a fresh animation advances one nominal frame, not the time spent setting it up.
    double seconds = last == 0 ? 1.0 / 120 : double(now.QuadPart - last) / double(frequency.QuadPart);
    last = now.QuadPart;
    seconds = std::min(seconds, 0.1) * pace;
    ++frames;
    // Steps may start or stop other steps, so run over a copy. One stopped or replaced meanwhile is not run, and only
    // the registration that finished is removed: a step started again from inside this frame stays.
    auto current = steps;
    auto registered = [this](const Entry& copy) {
        return std::find_if(steps.begin(), steps.end(), [&](const Entry& e) { return e.key == copy.key && e.serial == copy.serial; });
    };
    ticking = true;
    for (auto& entry : current) {
        if (registered(entry) == steps.end() || entry.step(seconds)) continue;
        auto done = registered(entry);
        if (done != steps.end()) steps.erase(done);
    }
    ticking = false;
    // the drawing asked for during the frame, once per window.
    std::vector<Deferred> due;
    due.swap(later);
    for (auto& job : due) job.work();
}

void FrameClock::Later(const void* key, std::function<void()> work) {
    if (!ticking) {
        work();
        return;
    }
    for (auto& job : later)
        if (job.key == key) {
            job.work = std::move(work);
            return;
        }
    later.push_back(Deferred{key, std::move(work)});
}

namespace {
// Anything that holds the UI thread long enough to be felt is written down with what it was.
constexpr ULONGLONG kStall = 200;

void Dispatch(const MSG& message) {
    const ULONGLONG began = GetTickCount64();
    const unsigned modal = modalLoops;
    TranslateMessage(&message);
    DispatchMessageW(&message);
    const ULONGLONG took = GetTickCount64() - began;
    if (took < kStall || modal != modalLoops) return;
    char window[96] = "", text[200];
    if (message.hwnd) GetClassNameA(message.hwnd, window, ARRAYSIZE(window));
    std::snprintf(text, sizeof(text), "%llu ms in message 0x%04x (wParam %llu) of %s", took, message.message,
                  static_cast<unsigned long long>(message.wParam), message.hwnd ? window : "a hook or timer");
    Log("stall", text);
}
}  // namespace

int RunMessageLoop() {
    MSG message;
    // an animation that never settles keeps the whole app drawing every frame; log it once a minute.
    ULONGLONG busySince = 0, busyLogged = 0;
    for (;;) {
        auto& clock = FrameClock::Instance();
        if (clock.Active()) {
            ULONGLONG now = GetTickCount64();
            if (!busySince) busySince = now;
            if (now - busySince > 20000 && now - busyLogged > 60000) {
                busyLogged = now;
                Log("clock", "animating for " + std::to_string((now - busySince) / 1000) + " s, " + std::to_string(clock.Count()) + " steps");
            }
        } else {
            busySince = 0;
        }
        if (!clock.Active()) {
            // At rest: sleep until a message arrives.
            BOOL got = GetMessageW(&message, nullptr, 0, 0);
            if (got <= 0) return got == 0 ? int(message.wParam) : 1;
            Dispatch(message);
            continue;
        }
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return int(message.wParam);
            Dispatch(message);
        }
        const ULONGLONG began = GetTickCount64();
        clock.Tick();
        if (GetTickCount64() - began >= kStall) Log("stall", std::to_string(GetTickCount64() - began) + " ms in an animation frame");
        // Wait for the next frame so drawing follows the display's own rate instead of spinning a core.
        FramePacer::Instance().Wait();
        while (clock.Early()) FramePacer::Instance().Wait();
    }
}

}  // namespace otb
