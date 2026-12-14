#pragma once
#include <functional>
#include <string>

#include "ui/TextField.h"

namespace otb {

// The search field of Start and all apps (LauncherSearchField + the WPF TextBox in it): 44 high, radius 22, #20FFFFFF
// with a stroke that turns #8DB7FF while it has the keyboard, the search glyph, and the hint until something is typed.
// Typed text goes to the search window: once a character is committed and no syllable is being composed (the C#
// QueueSearch), handOver is called with it.
class LauncherField {
public:
    LauncherField();
    // Where it was last drawn.
    D2D1_RECT_F drawn{};
    std::function<void(const std::wstring&)> handOver;
    std::function<void()> redraw;

    // Empty and focused, with the caret blinking (call when the panel opens).
    void Reset(HWND window);
    // `arrived`: seconds into a Fluid panel's arrival (see LauncherPanel::Arrived); 100 once there.
    void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, double arrived = 100, bool compact = false);
    // Keyboard, IME and the blink timer.
    bool Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result);
    void Focus(HWND window) { field.Focus(window, true); }
    void Unfocus(HWND window) { field.Focus(window, false); }
    bool Focused() const { return field.Focused(); }

private:
    TextField field;
    HWND owner = nullptr;

    void DrawSearchText(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, double& arrived, bool& compact,
        float& height, auto& brush);
};

}  // namespace otb
