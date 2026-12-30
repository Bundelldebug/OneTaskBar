#include "island/Island.h"

#include <windowsx.h>
#include <cmath>
#include "island/IslandParts.h"
#include "ui/Style.h"

namespace otb {
bool Island::TrackHeldContent(LPARAM& lParam, const float& scale) {
    longPressed = false;
    heldAt = POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    const float x = heldAt.x / scale, y = heldAt.y / scale;
    bool control = false;
    for (const auto& spot : spots)
        if (spot.id != kHead && island::Inside(spot.rect, x, y)) control = true;
    heldSource = content.source;
    gestureDown = !control && island::Inside(current, x, y) && (content.kind == Kind::Compact || content.kind == Kind::Card);
    if (gestureDown) {
        SetCapture(surface.Handle());
        if (Present(heldSource)) {
            holdArmed = true;
            SetTimer(surface.Handle(), kHold, 550, nullptr);
        }
    }
    if (squircled && content.kind == Kind::Compact) {
        pressed = true;
        Render();
    }
    return true;
}

bool Island::ApplyGestureScale(LPARAM& lParam, const float& scale) {
    const bool gesture = gestureDown;
    const float dx = (GET_X_LPARAM(lParam) - heldAt.x) / scale, dy = (GET_Y_LPARAM(lParam) - heldAt.y) / scale;
    gestureDown = false;
    CancelHold();
    if (longPressed) return true;
    pressed = false;
    if (squircled && gesture) {
        if (content.kind == Kind::Compact && std::abs(dx) > 22 && std::abs(dx) > std::abs(dy)) {
            Step_(dx < 0 ? 1 : -1);
            return true;
        }
        if (content.kind == Kind::Card && std::abs(dy) > 24 && std::abs(dy) > std::abs(dx)) {
            StepDeck(dy < 0 ? 1 : -1);
            return true;
        }
    }
    Press(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
    Render();
    return true;
}

bool Island::GestureMessage(UINT message, WPARAM w, LPARAM l) {
    const float scale = surface.Scale();
    switch (message) {
    case WM_LBUTTONDOWN: {
        return TrackHeldContent(l, scale);
    }
    case WM_MOUSEMOVE:
        if (holdArmed && (std::abs(GET_X_LPARAM(l) - heldAt.x) > 8 * scale || std::abs(GET_Y_LPARAM(l) - heldAt.y) > 8 * scale)) {
            holdArmed = false;
            KillTimer(surface.Handle(), kHold);
        }
        return false;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (content.kind == Kind::Compact) Step_(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1);
        else if (squircled && content.kind == Kind::Card) StepDeck(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1);
        return true;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        gestureDown = false;
        CancelHold();
        if (pressed) {
            pressed = false;
            Render();
        }
        return true;
    case WM_LBUTTONUP: {
        return ApplyGestureScale(l, scale);
    }
    case WM_RBUTTONUP:
        if (squircled && Ordered().size() > 1) SourceList();
        else if (!fixedProbe) OpenSource(content.source);
        return true;
    default:
        return false;
    }
}
}  // namespace otb
