#pragma once
#include <windows.h>
#include <d2d1_1.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "activity/Activities.h"

namespace otb {

class Surface;

// The live activities beside the dock, after the media capsule (which is one of them): at most three in all, two when
// the room before the start piece is too small even for round chips. A chip shows its symbol and time (only the symbol
// when tight); a press stretches it into a black capsule with its keys and the time large, as the reference video.
class ActivityChips {
public:
    // What fits: how many chips beside the media, whether they are only round symbols, and the most the media capsule
    // may take of the room.
    struct Plan {
        int chips = 0;
        bool round = false;
        float mediaRoom = 0;
    };
    // `gap`: the room (DIPs) from the screen's margin to the start piece; `waiting`: activities besides the media.
    static Plan Arrange(float gap, bool media, int waiting);
    // --activity-test
    static bool SelfTest(std::string& report);
    static bool CheckClock();
    bool FlightTarget(HMONITOR on, RECT& rect) const;
    void FlightBump(double progress);

    // Where the media capsule is: shown, its right edge, the line's top, the room before the start piece, and the
    // monitor with its drawing scale. All DIPs of that monitor at that scale.
    struct Place {
        bool shown = true;  // false: something covers the screen
        bool media = false;
        float mediaRight = 0, mediaBottom = 0;  // the capsule's right edge (or bottom, on a side dock)
        float top = 0;                          // the dock line
        float gap = 0;
    };
    ActivityChips(std::function<Place()> place, std::function<HMONITOR()> monitor);
    ~ActivityChips();
    // Reads the activities and where the media capsule is again.
    void Refresh();
    void Fold();
    bool Expanded() const { return open >= 0; }
    // Actual chip width, including the leading media gap only when media is present.
    float Reserved(float gap, bool media) const;
    // The chips' length down a side dock.
    float SideLength(bool media) const;
    std::function<void()> expanding;
    // An activity came, went or changed state; without it the chips just refresh.
    std::function<void()> changed;
    // --activity-shot: opens the chip at `index`.
    void ProbeOpen(int index) { Open(index); }
    HWND Handle() const;

private:
    friend class DockDisplays;
    friend bool activity::CheckNotifications();
    enum Hot : int { kOpen = 1, kClose, kStop, kCard, kMore, kToggle, kReset, kLap, kChip = 100 };
    struct Box {
        float x = 0, y = 0, w = 0, h = 0;
    };
    void CancelHold();
    bool Message(UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Open(int index);
    void OpenAny(int index);
    void ShowList();
    void Layout();
    void ReadItems();
    Box CardBox() const;
    void Paint();
    void PlaceWindow();
    void Tick();
    void Animate();
    static LRESULT CALLBACK OutsideHook(int code, WPARAM w, LPARAM l);

    std::function<Place()> place;
    std::function<HMONITOR()> monitor;
    std::unique_ptr<Surface> surface;
    std::vector<activity::Item> items;
    std::vector<Box> chips;  // where each shown item's chip is
    Box card, host;
    bool round = false;
    int open = -1;           // the item whose card is open
    activity::Kind openKind = activity::Kind::Timer;
    std::wstring openKey, preferredKey;
    std::function<void(const activity::Item&)> probeOpen;
    bool fixedProbe = false;
    std::function<void(const activity::Item&, activity::Control)> probeControl;
    POINT heldAt{};
    int heldIndex = -1;
    bool longPressed = false;
    float flightLight = 0;
    double grow = 0;         // 0 chip .. 1 card
    double growTime = 0, growFrom = 0, growTo = 0;
    bool shown = false;
    int pressed = 0;
    struct Spot {
        D2D1_RECT_F rect;
        int id;
    };
    std::vector<Spot> spots;
    HHOOK outside = nullptr;
};

}  // namespace otb
