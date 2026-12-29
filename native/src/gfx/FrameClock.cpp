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
#include "core/ProcessorTicks.h"
#include "core/RustFeatures.h"
#include "core/WorkProfile.h"
#include "gfx/FramePacer.h"

namespace otb {
namespace {
constexpr double kInterval60 = 1.0 / 66.0;
// Decoration (the media wave) moves about a DIP per picture at 30 to 36 a second. What a picture costs is handing it to
// the desktop compositor, not drawing it: what moves for minutes is a Sprite, whose steps cost a fifth of a picture.
constexpr double kPassiveInterval = 1.0 / 38.0;
constexpr double kFirstFrame = 1.0 / 120;
// After a hitch the motion goes on from about where it was instead of leaping to where it would have been.
constexpr double kLongestStep = 1.0 / 20;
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
            entry.fresh = false;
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

bool FrameClock::Decoration() const {
    return !steps.empty() && later.empty() && std::all_of(steps.begin(), steps.end(), [](const Entry& e) { return e.passive; });
}

bool FrameClock::Unseen() const { return Decoration() && !otb_display_on(); }

double FrameClock::DueIn() const {
    if (last == 0 || steps.empty()) return 0;
    const double interval = Decoration() ? kPassiveInterval : limited ? kInterval60 : 0;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return std::max(0.0, interval - double(now.QuadPart - last) / double(frequency.QuadPart));
}

bool FrameClock::Early() const {
    return DueIn() > 0;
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
        // A new animation starts from its first picture: the time its window took to open is not part of it, even when
        // something else was already moving.
        double advance = active->fresh ? std::min(seconds, kFirstFrame) : seconds;
        active->fresh = false;
        if (active->passive) {
            active->passiveTime += advance;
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

void FrameClock::Woke() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    woke = now.QuadPart;
}

void FrameClock::Tick() {
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    const long long began = now.QuadPart;
    if (woke > last) now.QuadPart = woke;
    woke = 0;
    // The first frame of a fresh animation advances one nominal frame, not the time spent setting it up.
    double seconds = last == 0 ? kFirstFrame : double(now.QuadPart - last) / double(frequency.QuadPart);
    const double raw = last == 0 ? 0 : seconds;
    last = now.QuadPart;
    seconds = std::min(seconds, kLongestStep);
    ++frames;
    // Steps may start or stop other steps, so run over a copy. One stopped or replaced meanwhile is not run, and only
    // the registration that finished is removed: a step started again from inside this frame stays.
    auto current = steps;
    AdvanceActiveSteps(current, frequency, seconds);
    // the drawing asked for during the frame, once per window.
    // Work that asks for more leaves it to the next frame.
    for (size_t jobs = later.size(); jobs > 0 && !later.empty(); --jobs) {
        auto job = std::move(later.front());
        later.erase(later.begin());
        job.work();
    }
    if (trace) {
        LARGE_INTEGER done;
        QueryPerformanceCounter(&done);
        trace->push_back({raw * 1000, double(done.QuadPart - began) * 1000 / double(frequency.QuadPart), bounded});
        bounded = !steps.empty() && std::all_of(steps.begin(), steps.end(), [](const Entry& e) { return e.passive; });
    }
}

void FrameClock::Later(const void* key, std::function<void()> work) {
    if (!ticking) {
        work();
        return;
    }
    Soon(key, std::move(work));
}

void FrameClock::Soon(const void* key, std::function<void()> work) {
    if (!ticking && steps.empty()) {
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

// LoopProfile(): where the UI thread's time goes while the app is at rest. Only window class names, message numbers and
// timer ids are kept; the 20 busiest are written to the log every 30 s.
struct LoopCost {
    double microseconds = 0, cycles = 0;
    unsigned count = 0;
};
void Account(const std::string& key, double microseconds, double cycles) {
    static std::map<std::string, LoopCost> costs;
    static ULONGLONG reported = GetTickCount64();
    static unsigned long long ticks = ProcessorTicks();
    auto& cost = costs[key];
    cost.microseconds += microseconds;
    cost.cycles += cycles;
    ++cost.count;
    const ULONGLONG now = GetTickCount64();
    if (now - reported < 30000) return;
    const unsigned long long counted = ProcessorTicks();
    const double perMs = double(counted - ticks) / double(now - reported);
    ticks = counted;
    reported = now;
    std::vector<std::pair<std::string, LoopCost>> rows(costs.begin(), costs.end());
    costs.clear();
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.microseconds > b.second.microseconds; });
    for (size_t i = 0; i < rows.size() && i < 20; ++i)
        Log("loop", rows[i].first + ": " + std::to_string(rows[i].second.count) + " x, " + std::to_string(int(rows[i].second.microseconds / 1000)) + " ms, cpu " +
                        std::to_string(int(rows[i].second.cycles / perMs)) + " ms");
}

// One piece of the UI thread's work: how long it took and how much of the processor it had.
class LoopSpan {
public:
    LoopSpan() : on(LoopProfile()) {
        if (!on) return;
        QueryPerformanceCounter(&from);
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
    }
    void End(const std::string& key) {
        if (!on) return;
        LARGE_INTEGER to{}, frequency{};
        ULONG64 now = 0;
        QueryThreadCycleTime(GetCurrentThread(), &now);
        QueryPerformanceCounter(&to);
        QueryPerformanceFrequency(&frequency);
        Account(key, double(to.QuadPart - from.QuadPart) * 1e6 / double(frequency.QuadPart), double(now - cycles));
    }
    void End(const MSG& message) {
        if (!on) return;
        char window[64] = "", key[160];
        if (message.hwnd) GetClassNameA(message.hwnd, window, ARRAYSIZE(window));
        std::snprintf(key, sizeof(key), "%s 0x%04x%s%llu", message.hwnd ? window : "thread", message.message,
                      message.message == WM_TIMER ? " timer " : " ", message.message == WM_TIMER ? static_cast<unsigned long long>(message.wParam) : 0ull);
        End(std::string(key));
    }

private:
    bool on;
    LARGE_INTEGER from{};
    ULONG64 cycles = 0;
};

void Dispatch(const MSG& message) {
    const ULONGLONG began = GetTickCount64();
    const unsigned modal = modalLoops;
    LoopSpan span;
    TranslateMessage(&message);
    DispatchMessageW(&message);
    span.End(message);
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
    LoopSpan drawn;
    clock.Tick();
    drawn.End("frame");
    if (GetTickCount64() - began >= kStall) Log("stall", std::to_string(GetTickCount64() - began) + " ms in an animation frame");
    // Wait for the next frame so drawing follows the display's own rate instead of spinning a core.
    if (clock.Active() && !clock.Decoration()) {
        LoopSpan waited;
        FramePacer::Instance().Wait();
        while (clock.Early())
            FramePacer::Instance().Wait();
        clock.Woke();
        waited.End("frame wait");
    }
}

// The messages waiting now, for 4 ms at most, then one frame. False when WM_QUIT arrived.
static bool FrameTurn(MSG& message) {
    auto& clock = FrameClock::Instance();
    // A busy producer can keep the queue nonempty indefinitely. Reserve time for a frame
    // without dropping messages or polling while idle. The compositor still paces drawing.
    const double deadline = RealSeconds() + .004;
    for (;;) {
        LoopSpan looked;
        const bool got = PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);
        looked.End("peek");
        if (!got) break;
        if (message.message == WM_QUIT) return false;
        Dispatch(message);
        if (!clock.Active() || RealSeconds() >= deadline) break;
    }
    if (clock.Decoration()) {
        // The pointer and the keys do not wait for a picture that is only decoration.
        // Rest already paces passive sprites. Waiting for a compositor tick as well
        // can add another refresh interval after the animation deadline.
        if (!FramePacer::Instance().Rest(clock.DueIn())) return true;
        if (clock.Early()) return true;
        clock.Woke();
    }
    if (clock.Active()) DispatchTimedMessage(clock);
    return true;
}

void RunMessagesFor(unsigned milliseconds) {
    MSG message;
    const ULONGLONG until = GetTickCount64() + milliseconds;
    for (ULONGLONG now = GetTickCount64(); now < until; now = GetTickCount64()) {
        if (!FrameClock::Instance().Active())
            MsgWaitForMultipleObjectsEx(0, nullptr, DWORD(until - now), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (!FrameTurn(message)) return PostQuitMessage(int(message.wParam));
    }
}

int RunMessageLoop() {
    MSG message;
    otb_display_watch();
    // an animation that never settles keeps the whole app drawing every frame; log it once a minute.
    ULONGLONG busySince = 0, busyLogged = 0;
    for (;;) {
        auto& clock = FrameClock::Instance();
        const bool still = !clock.Active() || clock.Unseen();
        if (!still && !clock.Decoration()) {
            ULONGLONG now = GetTickCount64();
            if (!busySince) busySince = now;
            if (now - busySince > 20000 && now - busyLogged > 60000) {
                busyLogged = now;
                Log("clock", "animating for " + std::to_string((now - busySince) / 1000) + " s, " + std::to_string(clock.Count()) + " steps");
            }
        } else {
            busySince = 0;
        }
        if (still) {
            // At rest: sleep until a message arrives.
            BOOL got = GetMessageW(&message, nullptr, 0, 0);
            if (got <= 0) return got == 0 ? int(message.wParam) : 1;
            Dispatch(message);
            continue;
        }
        if (!FrameTurn(message)) return int(message.wParam);
    }
}

}  // namespace otb
