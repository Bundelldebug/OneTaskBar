#pragma once
#include "gfx/Graphics.h"
#include <array>
#include <cstdint>
#include <string>
namespace otb::reference_ai {
struct Window { double used=-1; std::int64_t reset=0; }; // Used %, not remaining. -1 means unavailable.
struct Today { std::int64_t sessions=-1, input=-1, cached=-1, output=-1; };
struct Service {
    Window session, week;
    std::wstring plan, currency;
    double balance=-1;
    std::int64_t observed=0;
    bool stale=false;
    Today today;
    std::array<double,7> daily{{-1,-1,-1,-1,-1,-1,-1}}; // measured % of weekly allowance for each day, oldest first
};
struct Data { Service codex, claude, deepseek; std::int64_t now=0; bool sample=false; };
bool Handles(const std::string&);
float CompactWidth(const std::string&);
float Height(const std::string&);
std::wstring CompactText(const Data&, const std::string&);
void DrawCompact(ID2D1DeviceContext*, const Data&, const std::string&, D2D1_RECT_F, D2D1_COLOR_F ink);
void DrawCard(ID2D1DeviceContext*, const Data&, const std::string&, D2D1_RECT_F);
void Refresh(Data&); // UI-thread only, shared cache for all visible bars; no provider requests.
std::wstring SourceFolder();
int ClaudeStatusLine(); // Explicit --claude-statusline command; never starts the dock.
bool OpenSetup(); // ONLY on a person's explicit setup click. Creates the documented opt-in status-line helper and opens setup.
bool Fixture(Data&); // Isolated capture/test commands only, never a fallback for Refresh.
bool Check(std::string& report);
}
