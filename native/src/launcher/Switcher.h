#pragma once
#include <optional>
#include <windows.h>
#include <dwmapi.h>

#include <functional>
#include <string>
#include <vector>

#include "ui/FluidArrival.h"
#include "gfx/Surface.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"

namespace otb {

// The Alt+Tab switcher (C# WindowSwitcherManager / WindowSwitcherView): a glass strip at the top of the foreground
// window's monitor with up to five cards in z-order (most recently used first), each the app's icon, a live DWM
// thumbnail and, when chosen, the names. Releasing Alt or Enter brings the chosen window forward; Escape, another key
// or a press outside closes it. The keys come from the hook in shell/StartKey.
class WindowSwitcher {
public:
    WindowSwitcher();
    ~WindowSwitcher();
    WindowSwitcher(const WindowSwitcher&) = delete;
    WindowSwitcher& operator=(const WindowSwitcher&) = delete;

    void Cycle(bool reverse, bool allMonitors = false);
    void Navigate(int key);  // arrows, Home, End; Delete closes the chosen window
    void Finish(bool commit);
    // Typing while Alt is held (Oriel's Alt+Tab): the cards narrow to the windows whose app name or title match.
    void Type(wchar_t character);
    void Erase();
    bool Active() const { return !all.empty(); }
    // Closes panels and popups before the strip appears (ShellController.PrepareWindowSwitcher).
    std::function<void()> prepare;
    // The strip closed (the keyboard hook stops taking keys).
    std::function<void()> ended;
    // --panel-probe: shows the strip over the open windows without any keys.
    void ProbeShow();
    HWND Handle() const { return surface.Handle(); }
    // --oriel-test: the frame sliding to the next card and the strip narrowing after typing, on made-up windows,
    // with pictures in `folder` (no keys sent, no window brought forward).
    static bool CheckMotion(std::string& report, const std::wstring& folder);

private:
    friend class ActivationChecks;
    friend struct FeatureChecks;
    struct Tile {
        HTHUMBNAIL thumbnail = nullptr;
        D2D1_RECT_F card{}, image{};
        int index = 0;
    };
    void Open(int step, HWND foreground, bool allMonitors = false);
    void Filter();
    bool Fits(const AppWindow& window) const;
    void Arrange();
    void Page();
    void Render();
    void Release();
    void RetireStrip();
    void LeaveStrip();
    void Choose(int index);
    std::wstring NameOf(const AppWindow& window) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    int HitTile(float x, float y) const;
    static D2D1_RECT_F CloseKey(const Tile& tile);
    int HitClose(float x, float y) const;  // the close key of the chosen card, with its index
    void CloseWindowAt(int index);
    // Oriel's Alt+Tab (its video, frame by frame): the strip narrows or widens to the cards that match instead of
    // jumping, and the chosen card's frame slides from card to card.
    void PlaceStrip();
    void MoveThumbs();
    float Shift() const { return (drawnWidth - width) / 2; }
    D2D1_RECT_F Frame() const;
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    FluidArrival arrival;  // the Fluid UI's entrance
    std::vector<AppWindow> all, items;  // every window, and those matching `query`
    std::wstring query;
    std::vector<Tile> tiles;
    std::vector<HWND> closing;  // asked to close: once is enough
    bool overClose = false;
    std::vector<CatalogApp> catalog;
    HWND origin = nullptr;
    HMONITOR targetMonitor = nullptr;
    HHOOK outside = nullptr;
    POINT pointer{};
    int selected = 0, first = -1, visible = 1;
    float width = 0, height = 0, cardWidth = 0, previewHeight = 0;
    bool probing = false;
    // Once Alt is released, targeting ends immediately; only the outgoing image lives for this interval.
    double exitElapsed = -1;
    float exitHead = 1;
    float drawnWidth = 0, widthFrom = 0;  // the strip's width on screen while it changes, and where it started
    unsigned long long widthAt = 0, frameAt = 0;
    D2D1_RECT_F frameFrom{}, frameTo{};
    LONG workLeft = 0;
    int stripY = 0, legibility = 0;

    void ShapeSwitcher(float& scale, int& y);
    void DrawSwitcherTile(ID2D1DeviceContext*& context, auto& brush, float& scale);
    bool SelectSwitcherItem(WPARAM& wParam);
    static bool CheckSwitcherStrip(const std::wstring& folder, bool& passed, auto& expect, auto& pump,
        const bool& previousMode, auto& strip);
};

}  // namespace otb
