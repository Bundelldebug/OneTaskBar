#pragma once
#include <optional>
#include <windows.h>
#include <commctrl.h>

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "ui/FluidArrival.h"
#include "gfx/Surface.h"
#include "system/TrayIcons.h"
#include "system/PinnedTray.h"
#include "ui/Motion.h"

namespace otb {

// The hidden icons panel (C# TrayOverflowWindow): a glass square of 48 cells, normally up to five across, 8 beyond the tray
// chevron, that never takes the keyboard. A press hands the click to Explorer's own button, a right click opens its
// menu; pictures are read again every 250 ms, and the settings size (TrayPanelPercent) scales all of it.
class TrayPanel {
public:
    TrayPanel();
    ~TrayPanel();
    // Opens at the chevron (screen pixels; `below` for the top bar), or closes the open panel.
    void Toggle(const RECT& chevron, bool below);
    void Close();
    void TogglePinned(const RECT& anchor, bool below, std::shared_ptr<PinnedTraySource> source);
    bool Visible() const { return surface.Visible(); }
    // The overflow could not be read: the caller shows the Windows taskbar instead.
    std::function<void()> failed;
    // --panel-probe: how many icons the open panel shows.
    size_t Count() const { return items.size(); }

private:
    friend class PinnedTrayChecks;
    void Present();
    void ReadPinned(std::vector<PinnedTrayItem> next);
    void Dismiss();
    void End();
    void Render();
    void Animate(float to, bool leaving);
    int HitTest(float x, float y) const;
    void Tip(int index);
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    FluidArrival arrival;  // the Fluid UI's entrance
    std::unique_ptr<TraySession> session;
    std::shared_ptr<PinnedTraySource> pinned;
    std::vector<std::wstring> pinnedKeys;
    std::vector<TrayIconItem> items;
    std::vector<Com<ID2D1Bitmap>> bitmaps;
    D2D1_COLOR_F artworkInk{};
    Com<IUnknown> artworkDevice;
    RECT anchor{};
    bool under = false, opening = false, tracking = false, leaving = false, contextMenuOpen = false;
    ULONGLONG contextMenuAt = 0;
    LPARAM generation = 0;
    int pendingClick = -1;
    int columns = 1, hover = -1, down = -1;
    float requestedZoom = 1, zoom = 1, width = 0, height = 0;
    std::map<int, ButtonPress> presses;
    Tween shown;
    HHOOK outside = nullptr;

    void DrawTrayImages(ID2D1DeviceContext*& context);
    bool ReleaseSession(UINT& message, float& x, float& y, auto& react);
    void UpdateTrayItems();
    bool TrackTrayHover(float& x, float& y, auto& react);
    void DispatchPendingClick();
    void DragTrayItem();
    void AnimateTray(bool resizing = false);
    std::optional<bool> HandleTrayUpdate(UINT& message, WPARAM& wParam, LPARAM& lParam);
    std::optional<bool> HandleTrayPointer(UINT& message, WPARAM& wParam, float& x, float& y, auto& react);
};

}  // namespace otb
