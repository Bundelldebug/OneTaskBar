#pragma once
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "ui/TouchInput.h"

namespace otb::custom {

// a held Now Bar piece follows the pointer sideways a little, ever more stiffly, and
// springs back when let go. The window itself moves; it is put back exactly where it was.
struct Rubber {
    HWND window = nullptr;
    POINT start{};
    RECT origin{};
    bool held = false, dragged = false, vertical = false;
    bool free = false;  // follows the pointer exactly (a reorder drag), within [lowest, highest]
    float lowest = -1e6f, highest = 1e6f;
    float offset = 0, pull = 0, scale = 1;

    void Down(HWND target, float dpiScale, bool upDown = false) {
        vertical = upDown;
        free = false;
        lowest = -1e6f;
        highest = 1e6f;
        FrameClock::Instance().Stop(this);
        if (window && offset != 0) Put(0);
        window = target;
        input::PointerPosition(&start);
        GetWindowRect(target, &origin);
        held = true;
        dragged = false;
        offset = pull = 0;
        scale = dpiScale > 0 ? dpiScale : 1;
    }
    // True once the pointer moved far enough to be a drag (a press that drags is not a click).
    bool Move() {
        if (!held || (style::DockVertical() && !vertical)) return dragged;
        POINT at;
        input::PointerPosition(&at);
        pull = vertical ? (at.y - start.y) / scale : (at.x - start.x) / scale;
        float rise = vertical ? (at.x - start.x) / scale : (at.y - start.y) / scale;
        if (!dragged && std::hypot(pull, rise) < 6) return false;
        dragged = true;
        if (free) {
            Put(std::clamp(pull, lowest, highest));
            return true;
        }
        // Up to 30 DIPs, each further step giving less.
        Put((pull < 0 ? -1.f : 1.f) * 30.f * (1.f - std::exp(-std::fabs(pull) / 55.f)));
        return true;
    }
    // Lets go: -1 / 1 when pulled well to the left / right, else 0. The piece springs back.
    int Up() {
        held = false;
        // Sideways: right is the next; up and down: up is the next.
        int direction = !dragged ? 0 : pull < -40 ? -1 : pull > 40 ? 1 : 0;
        if (vertical) direction = -direction;
        if (offset == 0) return direction;
        if (!style::Animations()) {
            Put(0);
            return direction;
        }
        FrameClock::Instance().Run(this, [this](double seconds) {
            float next = offset * float(std::exp(-seconds * 16));
            if (std::fabs(next) < .4f) {
                Put(0);
                return false;
            }
            Put(next);
            return true;
        });
        return direction;
    }
    // A reorder drag let go: the window stays where it was dragged (its owner moves it on from there).
    float Keep() {
        held = false;
        float was = offset;
        offset = 0;
        return was;
    }
    void Cancel() {
        held = false;
        FrameClock::Instance().Stop(this);
        if (offset != 0) Put(0);
    }
    ~Rubber() { FrameClock::Instance().Stop(this); }

private:
    void Put(float value) {
        offset = value;
        if (window && IsWindow(window))
            SetWindowPos(window, nullptr, origin.left + (vertical ? 0 : int(std::lround(value * scale))), origin.top + (vertical ? int(std::lround(value * scale)) : 0), 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
};

}  // namespace otb::custom
