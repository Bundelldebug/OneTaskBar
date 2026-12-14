#pragma once
#include <string>
#include <vector>

namespace otb::ai_usage {

enum class Service { ChatGPT, Claude, Antigravity };

struct Entry {
    Service service = Service::ChatGPT;
    std::wstring name;      // "ChatGPT", "Claude", "Antigravity"
    unsigned color = 0x10A37F;
    bool installed = false;
    int usedPercent = 0;    // 0..100 rolling window usage/quota estimate or exact session rate_limit
    bool exactLimit = false;
    std::wstring summary;   // e.g. "24%" or "여유 76%"
    std::wstring detail;    // e.g. "5시간 11회 · 142K tok" or "초기화 14:30"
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
