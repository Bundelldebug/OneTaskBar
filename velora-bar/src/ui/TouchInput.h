#pragma once
#include <windows.h>
#include <functional>

namespace otb::input {

enum class TouchScroll { None, Pixels, Pages, Swipe };

// One primary contact, in physical screen pixels. The Windows adapter and owned-window checks share Feed.
class TouchInput {
public:
    struct Sample {
        UINT message;
        UINT32 id;
        POINTER_FLAGS flags;
        POINT point;
        ULONGLONG time;
    };
    ~TouchInput() { Detach(); }
    void Bind(HWND window, std::function<TouchScroll()> scrolling = {});
    void Detach();
    bool Message(UINT message, WPARAM w, LPARAM l);
    void Feed(const Sample& sample);
    void Cancel();
    bool Active() const { return contact != 0; }
    bool Panning() const { return panning; }
    static TouchInput* For(HWND window);

private:
    friend bool PointerPosition(POINT* point);
    friend bool LeftPressed();
    void Emit(UINT message, WPARAM w, POINT at);
    void Pan(POINT at);
    HWND window = nullptr;
    std::function<TouchScroll()> scrolling;
    TouchScroll mode = TouchScroll::None;
    UINT32 contact = 0;
    UINT32 recentContact = 0;
    ULONGLONG recentAt = 0;
    POINT origin{}, last{}, emission{};
    ULONGLONG began = 0;
    bool panning = false, horizontal = false, dragged = false;
    double wheelRemainder = 0;

    void EmitLastSample(auto& sample);
    void ResolveTouchMode(auto& sample);
};

// Input handlers use the active contact; ordinary mouse input still reads the cursor/button normally.
bool PointerPosition(POINT* point);
bool LeftPressed();
bool TouchPanning();

}  // namespace otb::input
