#pragma once
#include <optional>
#include <windows.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "gfx/Surface.h"
#include "ui/Motion.h"

namespace otb {

// The apps that do not fit on the dock (C# DockOverflow): a dock-glass panel of 50 x 52 cells, at most eight across and
// 276 high (the wheel scrolls), above the "more" key. It opens by resting on the key or pressing it and closes 330 ms
// after the pointer leaves, or on a press elsewhere.
class DockOverflowPanel {
public:
    struct Entry {
        std::wstring name, source, identity;
        bool running = false;
    };

    DockOverflowPanel();
    ~DockOverflowPanel();
    // Opens above the key (`anchor`, screen pixels).
    void Open(const std::vector<Entry>& list, const RECT& anchor);
    void Close();
    // New contents while open; none closes it.
    void Update(const std::vector<Entry>& list);
    bool Visible() const { return surface.Visible() && !leaving; }
    // The pointer left the key (or the panel): close unless it comes back.
    void ScheduleClose();
    void KeepOpen();
    // A press (left) or a menu request (right) on the entry at this index; the panel is already closed.
    std::function<void(size_t index, bool menu)> chosen;

private:
    void Place();
    void Render();
    void Animate(float to, bool out);
    void End();
    int HitTest(float x, float y) const;
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    Surface surface;
    std::vector<Entry> entries;
    RECT anchor{};
    int columns = 1, hover = -1, down = -1;
    float width = 0, height = 0, scroll = 0, scrollMost = 0;
    bool leaving = false, tracking = false;
    std::map<int, ButtonPress> presses;
    Tween shown;
    HHOOK outside = nullptr;

    bool TrackOverflowPointer(float& x, float& y, auto& react);
    void DragOverflowItem();
    void CheckOverflowBounds();
    bool ReleaseOverflowItem(UINT& message, float& x, float& y, auto& react);
    std::optional<bool> HandleOverflowEvents(UINT& message, WPARAM& wParam, float& x, float& y, auto& react);
};

}  // namespace otb
