#include "gfx/FrameClock.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <filesystem>
#include <fstream>
#include "core/Json.h"
#include <string>

#include "core/Log.h"
#include "gfx/FramePacer.h"

namespace otb {
namespace {
constexpr double kPassiveInterval = 1.0 / 66.0;
struct ProfileRow { unsigned calls = 0; double totalMs = 0, maxMs = 0; };
std::map<std::string, ProfileRow> frameProfile;
bool ProfileFrames() {
    static const bool enabled = GetEnvironmentVariableW(L"ONETASKBAR_FRAME_PROFILE", nullptr, 0) != 0 && GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) != 0;
    return enabled;
}
void FlushProfile() {
    static auto last = GetTickCount64();
    const auto now = GetTickCount64();
    if (now - last < 5000) return;
    Json report = Json::Object(), rows = Json::Array();
    for (const auto& [name, values] : frameProfile) {
        Json row = Json::Object();
        row.Set("type", Json::Of(Widen(name)));
        row.Set("calls", Json::Of(double(values.calls)));
        row.Set("totalMs", Json::Of(values.totalMs));
        row.Set("maxMs", Json::Of(values.maxMs));
        rows.Push(std::move(row));
    }
    report.Set("windowMs", Json::Of(double(now - last)));
    report.Set("rows", std::move(rows));
    std::ofstream(std::filesystem::path(DataFolder()) / L"frame-profile.json", std::ios::binary) << report.Serialize();
    frameProfile.clear();
    last = now;
}
}  // namespace

FrameClock& FrameClock::Instance() {
    static FrameClock clock;
    return clock;
}

void FrameClock::Run(const void* key, Step step) {
    Register(key, std::move(step), false);
}

void FrameClock::RunPassive(const void* key, Step step) {
    Register(key, std::move(step), true);
}

void FrameClock::Register(const void* key, Step step, bool passive) {
    for (auto& entry : steps) {
        if (entry.key == key) {
            entry = {key, std::move(step), ++serials, passive};
            return;
        }
    }
    if (steps.empty()) last = 0;
    steps.push_back({key, std::move(step), ++serials, passive});
}

void FrameClock::Stop(const void* key) {
    steps.erase(std::remove_if(steps.begin(), steps.end(), [key](const Entry& e) { return e.key == key; }), steps.end());
    later.erase(std::remove_if(later.begin(), later.end(), [key](const Deferred& job) { return job.key == key; }), later.end());
}

bool FrameClock::Early() const {
    if (last == 0 || steps.empty()) return false;
    if (!limited && !std::all_of(steps.begin(), steps.end(), [](const Entry& e) { return e.passive; })) return false;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // A little under 1/60 s, so a 60 Hz display never skips and a 120 Hz one takes every other frame.
    return double(now.QuadPart - last) / double(frequency.QuadPart) < kPassiveInterval;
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

void FrameClock::AdvanceActiveSteps(std::vector<Entry>& current, const auto& frequency, double seconds) {
    auto registered = [this](const Entry& copy) {
        return std::find_if(steps.begin(), steps.end(), [&](const Entry& e) { return e.key == copy.key && e.serial == copy.serial; });
    };
    ticking = true;
    for (auto& entry : current) {
        auto active = registered(entry);
        if (active == steps.end()) continue;
        double advance = seconds;
        if (active->passive) {
            active->passiveTime += seconds;
            if (active->started && active->passiveTime < kPassiveInterval) continue;
            advance = active->passiveTime;
            active->passiveTime = 0;
            active->started = true;
        }
        bool keep;
        if (ProfileFrames()) {
            LARGE_INTEGER before{}, after{};
            QueryPerformanceCounter(&before);
            keep = entry.step(advance * pace);
            QueryPerformanceCounter(&after);
            auto& row = frameProfile[entry.step.target_type().name()];
            const double ms = (after.QuadPart - before.QuadPart) * 1000.0 / frequency.QuadPart;
            ++row.calls;
            row.totalMs += ms;
            row.maxMs = std::max(row.maxMs, ms);
        } else keep = entry.step(advance * pace);
        if (keep) continue;
        auto done = registered(entry);
        if (done != steps.end()) steps.erase(done);
    }
    if (ProfileFrames()) FlushProfile();
    ticking = false;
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
    // Steps may start or stop other steps, so run over a copy. One stopped or replaced meanwhile is not run, and only
    // the registration that finished is removed: a step started again from inside this frame stays.
    auto current = steps;
    AdvanceActiveSteps(current, frequency, seconds);
    // the drawing asked for during the frame, once per window.
    while (!later.empty()) {
        auto job = std::move(later.front());
        later.erase(later.begin());
        job.work();
    }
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

// ONETASKBAR_LOOP_PROFILE (any value): where the UI thread's time goes while the app is at rest. Only window class names,
// message numbers and timer ids are kept; the 20 busiest are written to the log every 30 s.
struct LoopCost {
    double microseconds = 0;
    unsigned count = 0;
};
bool LoopProfile() {
    // The installed app starts packaged and does not inherit the environment, so a flag file in the data folder does too.
    static const bool on = GetEnvironmentVariableW(L"ONETASKBAR_LOOP_PROFILE", nullptr, 0) > 0 ||
                           GetFileAttributesW((DataFolder() + L"\\loop-profile.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    return on;
}
void Account(const MSG& message, double microseconds) {
    static std::map<std::string, LoopCost> costs;
    static ULONGLONG reported = GetTickCount64();
    char window[64] = "", key[160];
    if (message.hwnd) GetClassNameA(message.hwnd, window, ARRAYSIZE(window));
    std::snprintf(key, sizeof(key), "%s 0x%04x%s%llu", message.hwnd ? window : "thread", message.message,
                  message.message == WM_TIMER ? " timer " : " ", message.message == WM_TIMER ? static_cast<unsigned long long>(message.wParam) : 0ull);
    auto& cost = costs[key];
    cost.microseconds += microseconds;
    ++cost.count;
    const ULONGLONG now = GetTickCount64();
    if (now - reported < 30000) return;
    reported = now;
    std::vector<std::pair<std::string, LoopCost>> rows(costs.begin(), costs.end());
    costs.clear();
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.microseconds > b.second.microseconds; });
    for (size_t i = 0; i < rows.size() && i < 20; ++i)
        Log("loop", rows[i].first + ": " + std::to_string(rows[i].second.count) + " x, " + std::to_string(int(rows[i].second.microseconds / 1000)) + " ms");
}

void Dispatch(const MSG& message) {
    const ULONGLONG began = GetTickCount64();
    const unsigned modal = modalLoops;
    LARGE_INTEGER from{}, to{}, frequency{};
    const bool profile = LoopProfile();
    if (profile) QueryPerformanceCounter(&from);
    TranslateMessage(&message);
    DispatchMessageW(&message);
    if (profile) {
        QueryPerformanceCounter(&to);
        QueryPerformanceFrequency(&frequency);
        Account(message, double(to.QuadPart - from.QuadPart) * 1e6 / double(frequency.QuadPart));
    }
    const ULONGLONG took = GetTickCount64() - began;
    if (took < kStall || modal != modalLoops) return;
    char window[96] = "", text[200];
    if (message.hwnd) GetClassNameA(message.hwnd, window, ARRAYSIZE(window));
    std::snprintf(text, sizeof(text), "%llu ms in message 0x%04x (wParam %llu) of %s", took, message.message,
                  static_cast<unsigned long long>(message.wParam), message.hwnd ? window : "a hook or timer");
    Log("stall", text);
}
}  // namespace

static void DispatchTimedMessage(auto& clock) {
    const ULONGLONG began = GetTickCount64();
    clock.Tick();
    if (GetTickCount64() - began >= kStall) Log("stall", std::to_string(GetTickCount64() - began) + " ms in an animation frame");
    // Wait for the next frame so drawing follows the display's own rate instead of spinning a core.
    if (clock.Active()) {
        FramePacer::Instance().Wait();
        while (clock.Early())
            FramePacer::Instance().Wait();
    }
}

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
        // A busy producer can keep the queue nonempty indefinitely. Reserve time for a frame
        // without dropping messages or polling while idle. The compositor still paces drawing.
        const double deadline = RealSeconds() + .004;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT)
                return int(message.wParam);
            Dispatch(message);
            if (!clock.Active() || RealSeconds() >= deadline)
                break;
        }
        if (!clock.Active())
            continue;
        DispatchTimedMessage(clock);
    }
}

}  // namespace otb
