#include "gfx/FrameClock.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <filesystem>
#include <fstream>
#include "core/Json.h"

#include "core/Log.h"
#include "gfx/FramePacer.h"

namespace otb {
namespace {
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
    auto registered = [this](const Entry& copy) {
        return std::find_if(steps.begin(), steps.end(), [&](const Entry& e) { return e.key == copy.key && e.serial == copy.serial; });
    };
    for (auto& entry : current) {
        if (registered(entry) == steps.end()) continue;
        bool keep;
        if (ProfileFrames()) {
            LARGE_INTEGER before{}, after{};
            QueryPerformanceCounter(&before);
            keep = entry.step(seconds);
            QueryPerformanceCounter(&after);
            auto& row = frameProfile[entry.step.target_type().name()];
            const double ms = (after.QuadPart - before.QuadPart) * 1000.0 / frequency.QuadPart;
            ++row.calls;
            row.totalMs += ms;
            row.maxMs = std::max(row.maxMs, ms);
        } else keep = entry.step(seconds);
        if (keep) continue;
        auto done = registered(entry);
        if (done != steps.end()) steps.erase(done);
    }
    if (ProfileFrames()) FlushProfile();
}

namespace {
// Anything that holds the UI thread long enough to be felt is written down with what it was.
constexpr ULONGLONG kStall = 200;

void Dispatch(const MSG& message) {
    const ULONGLONG began = GetTickCount64();
    TranslateMessage(&message);
    DispatchMessageW(&message);
    const ULONGLONG took = GetTickCount64() - began;
    if (took < kStall) return;
    char window[96] = "", text[200];
    if (message.hwnd) GetClassNameA(message.hwnd, window, ARRAYSIZE(window));
    std::snprintf(text, sizeof(text), "%llu ms in message 0x%04x (wParam %llu) of %s", took, message.message,
                  static_cast<unsigned long long>(message.wParam), message.hwnd ? window : "a hook or timer");
    Log("stall", text);
}
}  // namespace

int RunMessageLoop() {
    MSG message;
    for (;;) {
        auto& clock = FrameClock::Instance();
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
