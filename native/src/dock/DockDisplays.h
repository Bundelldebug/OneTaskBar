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
public:
    struct Display { HMONITOR handle = nullptr; std::wstring device; bool primary = false; std::wstring id; };
    struct Parts { Display display; bool apps = false, media = false, status = false; };
    static std::vector<Parts> Plan(const std::vector<Display>& screens, const std::wstring& dock, const std::wstring& media, const std::wstring& status);
    static bool CheckParts();
    static bool CheckAlignment();
    static bool CheckWorkArea();
    static std::vector<Display> Resolve(const std::vector<Display>& screens, const std::wstring& selection);
    static std::vector<Dock::Item> OpenOn(std::vector<Dock::Item> items, const std::function<bool(HWND)>& onScreen);
    static bool CheckSelection();
    static bool CheckRouting();
    DockDisplays(Dock& primary, NowBar& media, bool replace, std::function<void(HWND)> fullscreen);
    ~DockDisplays();
    void Rebuild();
    void ApplySettings();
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
    void RefreshWindows();
    void FoldMedia(NowBar* keep);
    void WatchPlacement(bool enabled);
    void WatchComponents();
    void RefreshComponentFullscreen(HWND foreground);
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
};
}  // namespace otb
