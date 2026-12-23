#include "core/WorkProfile.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core/Log.h"

namespace otb {
namespace {
constexpr ULONGLONG kReportEvery = 30000;
constexpr double kMegacycle = 1e6;

struct StepCost {
    ULONG64 total = 0, longest = 0;
    unsigned count = 0;
};
std::mutex gate;
std::map<std::string, StepCost> steps;
ULONGLONG reported = 0;

void Report() {
    std::vector<std::pair<std::string, StepCost>> rows(steps.begin(), steps.end());
    steps.clear();
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.total > b.second.total; });
    for (const auto& [name, cost] : rows)
        Log("work", name + ": " + std::to_string(cost.count) + " x, " + std::to_string(int(double(cost.total) / kMegacycle)) +
                        " Mcycles, longest " + std::to_string(int(double(cost.longest) / kMegacycle)));
}
}  // namespace

bool LoopProfile() {
    // The installed app starts packaged and does not inherit the environment, so a flag file in the data folder does too.
    static const bool on = GetEnvironmentVariableW(L"ONETASKBAR_LOOP_PROFILE", nullptr, 0) > 0 ||
                           GetFileAttributesW((DataFolder() + L"\\loop-profile.flag").c_str()) != INVALID_FILE_ATTRIBUTES;
    return on;
}

WorkSpan::WorkSpan(const char* step) : name(LoopProfile() ? step : nullptr) {
    if (name) QueryThreadCycleTime(GetCurrentThread(), &began);
}

WorkSpan::~WorkSpan() {
    if (!name) return;
    ULONG64 ended = began;
    QueryThreadCycleTime(GetCurrentThread(), &ended);
    std::lock_guard<std::mutex> lock(gate);
    auto& cost = steps[name];
    cost.total += ended - began;
    cost.longest = std::max(cost.longest, ended - began);
    ++cost.count;
    const ULONGLONG now = GetTickCount64();
    if (!reported) reported = now;
    if (now - reported < kReportEvery) return;
    reported = now;
    Report();
}

}  // namespace otb
