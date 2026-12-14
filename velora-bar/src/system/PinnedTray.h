#pragma once
#include "system/TrayIcons.h"

namespace otb {
struct PinnedTrayItem {
    std::wstring key, name;
    TrayIconImage image;
    bool operator==(const PinnedTrayItem&) const = default;
};

// Reads only the notification icons already visible on Explorer's taskbar. It never opens the overflow,
// changes pinning, installs a shell hook or registers another notification icon.
class PinnedTraySource {
public:
    static constexpr UINT kChanged = WM_APP + 193;
    struct Counters { unsigned scans = 0, captures = 0, publications = 0, actions = 0, rejected = 0; };
    PinnedTraySource();
    ~PinnedTraySource();
    void Subscribe(HWND window);
    void Unsubscribe(HWND window);
    std::vector<PinnedTrayItem> Items() const;
    void Invoke(const std::wstring& key, bool context);
    Counters Counts() const;
    // Own-window fixture only. An invalid fixture can never fall back to Explorer.
    static std::shared_ptr<PinnedTraySource> ForFixture(HWND root);
    static bool Check();
private:
    explicit PinnedTraySource(HWND fixture);
    struct State;
    std::shared_ptr<State> state;

    static void CheckTrayNameChange(auto& record, auto& fixture, HWND& root, HWND& beta, auto& host, auto& view, auto& source,
        auto& click, std::wstring& stale);
    static bool FinishTrayReport(bool& passed, auto& checks, HWND& root, auto& host, auto& source);
    static void CheckStalledTray(auto& record, HWND& root);
    static void CheckTrayPress(auto& record, auto& fixture, HWND& beta, auto& host, auto& source, auto& click);
    static void CheckTrayRead(auto& record, auto& fixture, HWND& root, HWND& beta, auto& host, auto& view, auto& source,
        auto& draw);
    static void PumpTrayView(auto& host, auto& view, auto& draw);
    static void CheckPeerFilter(auto& record);
    static bool ExerciseClassicTray(bool& passed, auto& checks, auto& record);
};
}
