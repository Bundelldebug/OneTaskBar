#include "ui/TouchInput.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace otb::input {
namespace {
constexpr wchar_t kProperty[] = L"OneTaskBar.TouchInput";
constexpr ULONGLONG kHold = 350, kContextHold = 600;
thread_local TouchInput* current = nullptr;
thread_local TouchInput* dispatching = nullptr;
}

void TouchInput::Bind(HWND owner, std::function<TouchScroll()> scroll) {
    Detach();
    window = owner;
    scrolling = std::move(scroll);
    SetPropW(window, kProperty, this);
}

void TouchInput::Detach() {
    if (current == this)
        current = nullptr;
    if (dispatching == this)
        dispatching = nullptr;
    if (window && IsWindow(window))
        RemovePropW(window, kProperty);
    window = nullptr;
    contact = 0;
    recentContact = 0;
    scrolling = {};
}

TouchInput* TouchInput::For(HWND window) {
    return reinterpret_cast<TouchInput*>(GetPropW(window, kProperty));
}

bool PointerPosition(POINT* point) {
    TouchInput* source = dispatching ? dispatching : current;
    if (!source)
        return GetCursorPos(point);
    *point = dispatching ? source->emission : source->last;
    return true;
}

bool LeftPressed() {
    return (current && current->Active() && !current->Panning()) || (GetKeyState(VK_LBUTTON) & 0x8000);
}

bool TouchPanning() {
    return current && current->Panning();
}

void TouchInput::Emit(UINT message, WPARAM w, POINT at) {
    TouchInput* previous = dispatching;
    dispatching = this;
    emission = at;
    if (message != WM_MOUSEWHEEL)
        ScreenToClient(window, &at);
    SendMessageW(window, message, w, MAKELPARAM(short(at.x), short(at.y)));
    dispatching = previous;
}

void TouchInput::Cancel() {
    if (!contact)
        return;
    contact = 0;
    if (current == this)
        current = nullptr;
    if (!panning)
        Emit(WM_CANCELMODE, 0, last);
    if (GetCapture() == window)
        ReleaseCapture();
    Emit(WM_MOUSELEAVE, 0, last);
    panning = false;
}

void TouchInput::Pan(POINT at) {
    double scale = GetDpiForWindow(window) / 96.0;
    double distance = (horizontal ? at.x - last.x : at.y - last.y) / scale;
    if (mode == TouchScroll::Pages) {
        wheelRemainder += distance;
        while (std::abs(wheelRemainder) >= 48) {
            int direction = wheelRemainder > 0 ? 1 : -1;
            wheelRemainder -= direction * 48;
            Emit(WM_MOUSEWHEEL, MAKEWPARAM(0, short(direction * WHEEL_DELTA)), at);
        }
    } else {
        wheelRemainder += distance * WHEEL_DELTA / 48.0;
        int delta = int(wheelRemainder);
        wheelRemainder -= delta;
        if (delta)
            Emit(WM_MOUSEWHEEL, MAKEWPARAM(0, short(std::clamp(delta, -32767, 32767))), at);
    }
}

void TouchInput::EmitLastSample(auto& sample) {
    bool wasPanning = panning;
    contact = 0;
    if (current == this)
        current = nullptr;
    last = sample.point;
    double slop = 8 * GetDpiForWindow(window) / 96.0;
    bool moved = std::max(std::abs(last.x - origin.x), std::abs(last.y - origin.y)) >= slop;
    if (!wasPanning) {
        if (!dragged && ((moved && mode != TouchScroll::None) || sample.time - began >= kContextHold)) {
            Emit(WM_CANCELMODE, 0, last);
            if (!moved)
                Emit(WM_RBUTTONUP, 0, last);
        } else {
            if (moved && !dragged)
                Emit(WM_MOUSEMOVE, MK_LBUTTON, last);
            Emit(WM_LBUTTONUP, 0, last);
        }
    }
    if (GetCapture() == window)
        ReleaseCapture();
    Emit(WM_MOUSELEAVE, 0, last);
    panning = false;
}

void TouchInput::ResolveTouchMode(auto& sample) {
    int dx = sample.point.x - origin.x, dy = sample.point.y - origin.y;
    double slop = 8 * GetDpiForWindow(window) / 96.0;
    bool moved = std::max(std::abs(dx), std::abs(dy)) >= slop;
    ULONGLONG elapsed = sample.time - began;
    if (!panning && !dragged && mode != TouchScroll::None && moved && elapsed < kHold &&
        (mode == TouchScroll::Pages || std::abs(dy) >= std::abs(dx))) {
        panning = true;
        horizontal = mode == TouchScroll::Pages && std::abs(dx) > std::abs(dy);
        Emit(WM_CANCELMODE, 0, origin);
        if (GetCapture() == window)
            ReleaseCapture();
    }
    if (panning) {
        Pan(sample.point);
    } else if (mode == TouchScroll::None || elapsed >= kHold ||
               (mode == TouchScroll::Swipe && std::abs(dx) > std::abs(dy))) {
        dragged = dragged || moved;
        Emit(WM_MOUSEMOVE, MK_LBUTTON, sample.point);
    }
    last = sample.point;
    return;
}

void TouchInput::Feed(const Sample& sample) {
    if (!window || !sample.id)
        return;
    recentContact = sample.id;
    recentAt = GetTickCount64();
    if (sample.message == WM_POINTERDOWN) {
        if (contact || !(sample.flags & POINTER_FLAG_PRIMARY))
            return;
        if (current && current != this)
            current->Cancel();
        contact = sample.id;
        origin = last = sample.point;
        began = sample.time;
        panning = horizontal = dragged = false;
        wheelRemainder = 0;
        current = this;
        Emit(WM_MOUSEMOVE, 0, last);
        Emit(WM_LBUTTONDOWN, MK_LBUTTON, last);
        mode = scrolling ? scrolling() : TouchScroll::None;
        return;
    }
    if (!contact || sample.id != contact)
        return;
    if (sample.message == WM_POINTERCAPTURECHANGED || (sample.flags & POINTER_FLAG_CANCELED) ||
        (sample.message == WM_POINTERLEAVE && !(sample.flags & POINTER_FLAG_INCONTACT))) {
        Cancel();
        return;
    }
    if (sample.message == WM_POINTERUPDATE && (sample.flags & POINTER_FLAG_INCONTACT)) {
        return ResolveTouchMode(sample);
    }
    if (sample.message == WM_POINTERUP) {
        EmitLastSample(sample);
    }
}

bool TouchInput::Message(UINT message, WPARAM w, LPARAM l) {
    if (message == WM_CANCELMODE && dispatching != this && contact) {
        Cancel();
        return true;
    }
    if (message == WM_CAPTURECHANGED && contact && !panning && reinterpret_cast<HWND>(l) != window)
        Cancel();
    if (message != WM_POINTERDOWN && message != WM_POINTERUPDATE && message != WM_POINTERUP &&
        message != WM_POINTERENTER && message != WM_POINTERLEAVE && message != WM_POINTERCAPTURECHANGED)
        return false;
    UINT32 id = GET_POINTERID_WPARAM(w);
    if (message == WM_POINTERCAPTURECHANGED && contact && id == contact) {
        Cancel();
        return true;
    }
    POINTER_INPUT_TYPE type;
    bool typed = GetPointerType(id, &type);
    bool known = (contact && id == contact) || (recentContact && id == recentContact && GetTickCount64() - recentAt < 2000);
    if ((typed && type != PT_TOUCH) || (!typed && !known))
        return false;
    POINTER_FLAGS flags = POINTER_FLAGS(HIWORD(w));
    POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    Feed({message, id, flags, at, GetTickCount64()});
    return true;
}

}  // namespace otb::input
