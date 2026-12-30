#pragma once
#include "gfx/Colours.h"
#include <string>
#include <vector>

namespace otb::ai_usage {

enum class Service { ChatGPT, Claude, Antigravity };

struct Entry {
    Service service = Service::ChatGPT;
    std::wstring name;      // "ChatGPT", "Claude", "Antigravity · Gemini"
    unsigned color = colour::kChatGPT;
    bool installed = false;
    int usedPercent = 0;    // 0..100 5-hour rolling window usage/quota
    bool exactLimit = false;
    std::wstring summary;   // e.g. "24%"
    std::wstring detail;    // e.g. "5h · 초기화 14:30" or "5h · 142K tok"
    int weeklyPercent = 0;  // 0..100 weekly (7d) rolling window usage/quota
    bool exactWeekly = false;
    std::wstring weeklySummary; // e.g. "18%"
    std::wstring weeklyDetail;  // e.g. "주간 · 초기화 12/18 14:30"
    std::wstring launchAppId;
    std::wstring launchExe;
};

// Returns currently installed AI services (ChatGPT, Claude, Antigravity) with cached usage/quota metrics.
// Triggers an asynchronous background refresh when stale (>= 30s) without blocking the UI thread.
std::vector<Entry> Snapshot();

// True when at least one of ChatGPT, Claude, or Antigravity is installed on this PC.
bool HasAny();

// Short one-line compact text for the topbar pill (empty when no AI service is installed).
std::wstring CompactSummary();

// Launches or brings forward the chosen AI service app.
void OpenService(Service service);

// Test hook for deterministic isolated verification.
void SetProbeEntries(const std::vector<Entry>* entries);

}  // namespace otb::ai_usage
