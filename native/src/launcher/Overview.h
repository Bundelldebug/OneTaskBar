#pragma once
#include <optional>
#include <windows.h>
#include <dwmapi.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "desktop/Wallpaper.h"
#include "gfx/Surface.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"

namespace otb {

// The desktop overview (C# DesktopOverview / DesktopOverviewController / VirtualDesktops): a full-screen glass sheet
// on the pointer's monitor with a strip of virtual desktops at the top (its last picture, or its apps' icons), the
// chosen desktop's windows packed by their shapes with live DWM thumbnails, and 닫기 / 이 데스크톱으로 전환 /
// 데스크톱 닫기 below. Switching, adding and closing desktops use Windows' own shortcuts, sent from a worker.
class Overview {
public:
    Overview();
    ~Overview();
    Overview(const Overview&) = delete;
    Overview& operator=(const Overview&) = delete;

    // Opens, or closes when already open (the dock button and Win+Tab).
    void Toggle();
    void Dismiss();
    void HideNow();
    bool Visible() const { return surface.Visible() && !leaving; }
    HWND Handle() const { return surface.Handle(); }
    // Closes panels and popups before it appears.
    std::function<void()> prepare;
    // --panel-probe: opens without taking commands.
    void ProbeShow();

private:
    friend struct ReferenceShellChecks;
    struct Desktop {
        GUID id{};
        std::wstring name;
        std::vector<AppWindow> windows;
    };
    struct Picture {
        GUID id{};
        int width = 0, height = 0;
        std::vector<unsigned char> pixels;  // BGRA, opaque
    };
    struct Card {
        HTHUMBNAIL thumbnail = nullptr;
        D2D1_RECT_F box{}, image{}, close{};
        RECT origin{};
        SIZE sourceSize{};
        size_t window = 0;
    };
    enum Hot : int { kNone = -1, kBack = 1, kAdd, kPrevious, kNext, kDismiss, kSwitch, kRemove, kDesktop = 100, kCard = 400, kClose = 600 };

    static float ContentHeight(const MONITORINFO& info, float scale, float dockBelow);
    static void SafeInsets(const MONITORINFO& info, float scale, bool hasDock, float& left, float& top, float& right, float& bottom);
    float ContentLeft() const { return insetLeft; }
    float ContentTop() const { return insetTop; }
    float ContentRight() const { return std::max(insetLeft + 100.f, width - insetRight); }
    float ContentWidth() const { return ContentRight() - ContentLeft(); }
    void DrawBackdropPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, int mode);
    void Open();
    void Read();
    void Capture(const GUID& desktop, const RECT& monitor);
    void Arrange();  // the cards of the chosen desktop and their thumbnails
    void Release();
    void Render();
    void Select(int index);
    void ChangePage(int direction);
    // 0 switch (then bring `window` forward), 1 new desktop, 2 close.
    void Execute(int operation, HWND window = nullptr);
    void Animate();
    void Apply(double progress);
    void PlaceThumbnail(Card& card);
    int HitTest(float x, float y) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);

    Surface surface;
    std::vector<Desktop> desktops;
    std::vector<Picture> pictures;
    std::vector<Card> cards;
    std::vector<std::pair<D2D1_RECT_F, int>> spots;
    std::vector<CatalogApp> catalog;
    GUID current{};
    RECT monitor{};
    Wallpaper wallpaper{};
    RECT wallpaperMonitor{};
    ULONGLONG wallpaperReadAt = 0;
    float width = 0, height = 0, strip = 0, scrollStrip = 0;
    float insetLeft = 0, insetTop = 0, insetRight = 0;
    int selected = 0, pageStart = 0, hover = kNone, down = kNone;
    double progress = 0, from = 0, elapsed = 0;
    bool leaving = false, tracking = false, probing = false;

    void ReadDesktopPage();
    void DrawOverviewCard(auto& page, ID2D1DeviceContext*& context, auto& fill, auto& button, auto& icon);
    void DrawWindowImage(ID2D1DeviceContext*& context, auto& brush, auto& fill, auto& icon, float& middle,
        float& stripLeft, float& stripRight, auto& widths, float& x, size_t& index);
    void DrawDesktopStrip(float& away, ID2D1DeviceContext*& context, auto& brush, auto& fill, auto& button, auto& icon);
    void DrawOverviewAction(float& away, ID2D1DeviceContext*& context, auto& button);
    static void ExecuteDesktopCommand(const int& operation, const HWND& window, const GUID& target, const bool& single,
        const int& wait);
    void SelectWindowCard(int& hit);
    bool ActivateOverviewHit(LRESULT& result, float& x, float& y);
    bool TrackOverviewHit(float& x, float& y);
    bool MoveWindowSelection(WPARAM& wParam);
    std::optional<bool> DispatchOverviewInput(UINT& message, WPARAM& wParam, LRESULT& result, float& x, float& y);
};

}  // namespace otb
