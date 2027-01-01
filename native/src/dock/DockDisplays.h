#pragma once
#include <memory>
#include <functional>
#include <vector>
#include "dock/Dock.h"
#include "launcher/NowBar.h"
#include "launcher/ActivityChips.h"

namespace otb {

// DockDisplays.cs: selection follows device names, and a disconnected selection falls back to the primary screen.
class DockDisplays {
    friend class Dock;
public:
    struct Display { HMONITOR handle = nullptr; std::wstring device; bool primary = false; std::wstring id; };
    struct Parts { Display display; bool apps = false, media = false, status = false; };
    static std::vector<Parts> Plan(const std::vector<Display>& screens, const std::wstring& dock, const std::wstring& media, const std::wstring& status);
    static bool CheckParts();
    static bool CheckAlignment();
    static void CheckLaptopHeadline(auto& check, const Json& original);
    static bool CheckWorkArea();
    static std::vector<Display> Resolve(const std::vector<Display>& screens, const std::wstring& selection);
    static std::vector<Dock::Item> OpenOn(std::vector<Dock::Item> items, const std::function<bool(HWND)>& onScreen);
    static bool CheckSelection();
    static bool CheckRouting();
    DockDisplays(Dock& primary, NowBar& media, bool replace, std::function<void(HWND)> fullscreen);
    ~DockDisplays();
    void Rebuild();
    void ApplySettings();
    void RefreshIcons();
    void RefreshWindows();
    std::function<void()> beforeRebuild;
    size_t Count() const { return others.size(); }
    std::vector<ActivityChips*> Chips() const {
        std::vector<ActivityChips*> result;
        for (const auto& entry : others)
            if (entry.chips) result.push_back(entry.chips.get());
        return result;
    }
    // The other monitors' media bars.
    std::vector<NowBar*> Bars() const {
        std::vector<NowBar*> bars;
        for (const auto& entry : others)
            if (entry.media) bars.push_back(entry.media.get());
        return bars;
    }

private:
    struct Entry {
        Display display;
        std::unique_ptr<Dock> dock;
        std::unique_ptr<NowBar> media;
        std::unique_ptr<ActivityChips> chips;
    };
    static void CALLBACK Moved(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void FoldMedia(NowBar* keep);
    void WatchPlacement(bool enabled);
    void WatchComponents();
    static HWND ExternalWindow(HWND window);
    void RefreshComponentFullscreen(HWND foreground);
    // A surface that only passes over what is in front (Windows' Start, an overlay): never the fullscreen app itself.
    static bool Passing(HWND window);
    static bool CoversComponent(HWND window, HMONITOR monitor);
    static void CALLBACK ComponentForeground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    Dock& primary;
    NowBar& media;
    bool replace;
    std::function<void(HWND)> fullscreen;
    std::vector<Entry> others;
    HWINEVENTHOOK moved = nullptr, location = nullptr;
    HWINEVENTHOOK componentForeground = nullptr;
    HMONITOR configured = nullptr;
    bool rebuilding = false;
    static inline DockDisplays* active = nullptr;

    static auto CheckDockGeometry(auto& capacityScenes, auto& check, auto& dock, auto& bar, auto& chips,
        MONITORINFO& info, const float& scale, const float& width, float& left, bool& verify);
    static void CheckAlignedMedia(auto& check, auto& dock, auto& bar, auto& chips, const float& width,
        auto& filledCapacity);
    static bool ApplyAlignmentSettings(bool& passed, auto& checks, auto& capacityScenes, auto& check, auto& original);
    static void PrepareAlignmentFixture(auto& check, auto& original);
    static void CheckChipPlacement(auto& dock, auto& bar, auto& chips);
    static void CountMediaSlots(auto& check, auto& dock, auto& bar, auto& chips, auto& folded,
        auto& filledCapacity);
    static void CheckStartAlignment(auto& capacityScenes, auto& check);
    static void CheckStandaloneStatus(auto& check, auto& dock, auto& bar, auto& manager, auto& chips);
    static void CheckBorderless(auto& check, auto& dock, HWND cover);
    static void CheckLeftOverlay(auto& check, auto& dock, HWND cover, const WNDCLASSW& coverType, const MONITORINFO& screen, int& exits);
    static void CheckWindowedCover(auto& check, auto& dock, HWND cover, const MONITORINFO& screen, int& exits);
    static void CheckFalseReports(auto& check, auto& dock, HWND cover);
    static void CheckFullscreenExits(auto& check, auto& dock, HWND cover, const WNDCLASSW& coverType, const MONITORINFO& screen);
    static void CheckRevealedDock(auto& check, auto& dock);
    static bool SetDisplayFixture(bool& passed, auto& checks, auto& check, auto& original);
    static void CheckLegacyRouting(auto& check);
    static void CheckStatusPolicy(auto& check, auto& dock, auto& bar, auto& chips);
    void CreatePrimaryDock(auto& dock);
    void ConnectDisplayBar(auto& entry, auto& dock, auto& bar);
    void ConnectDisplayChips(auto& entry, auto& parts, auto& dock, auto& bar);
    void CreateDisplayEntry(auto& partsAt, auto& wanted, bool& watch);
    static void CheckReservationReuse(auto& check, int& removed, int& added, int& positioned, RECT& approved, auto& dock,
        RECT& changed);
    static void CheckRegistrationCount(auto& check);
};
}  // namespace otb
