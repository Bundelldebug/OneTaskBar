#pragma once
#include <optional>
#include <windows.h>

#include <functional>
#include <string>

#include "gfx/Graphics.h"

namespace otb {

// A one-line text box drawn with Direct2D, standing in for the C# WPF TextBox in the launcher fields: typing, the
// Korean IME (the syllable being composed is part of the text and underlined, as in WPF), caret and selection with
// the arrow, Home/End and Shift keys, Ctrl+A/C/X/V, Backspace/Delete, and a caret that blinks at the system rate.
// The owner window forwards its keyboard and IME messages to Message and draws it with Draw.
class TextField {
public:
    explicit TextField(size_t maxLength = 120) : limit(maxLength) {}

    // Called whenever the visible text (including a syllable being composed) changes.
    std::function<void()> changed;
    // Called when the caret should be redrawn (blink, move).
    std::function<void()> redraw;
    // Shows bullets instead of the text and refuses to copy it (the C# PasswordBox).
    bool masked = false;
    // The font weight (the Start folder name is semibold).
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;

    bool Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result);
    // Draws the text (or the placeholder when empty) in `box`, with the caret when focused. `origin` is where `box`
    // sits in the window's DIPs and `scale` the window's DPI scale, for the IME's candidate window.
    void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float size, D2D1_COLOR_F ink, const std::wstring& placeholder,
              D2D1_COLOR_F placeholderInk);
    void Focus(HWND window, bool focused);
    bool Focused() const { return focused; }
    bool Composing() const { return !composition.empty(); }
    // The committed text, and the text as shown (with the syllable being composed).
    const std::wstring& Committed() const { return text; }
    std::wstring Shown() const;
    void SetText(const std::wstring& value);
    void Clear() { SetText(L""); }
    // Selects all the text (a WPF TextBox SelectAll).
    void SelectAll() {
        anchor = 0;
        caret = text.size();
        if (redraw) redraw();
    }
    // For the blink timer: true while the caret is in its visible half.
    bool CaretOn() const;
    static UINT BlinkMilliseconds();

private:
    void Insert(const std::wstring& value);
    void EraseSelection();
    void Changed();
    void PlaceCandidates(HWND window);
    bool HasSelection() const { return anchor != caret; }
    void Copy(HWND window, bool cut);
    void Paste(HWND window);

    std::wstring text, composition;
    size_t caret = 0, anchor = 0, limit;
    bool focused = false;
    ULONGLONG blinkStart = 0;
    // Where the caret was last drawn (DIPs in the window), for the candidate window.
    D2D1_POINT_2F caretPoint{};
    float caretHeight = 16, drawScale = 1;

    bool HandleComposition(HWND& window, LPARAM& lParam, LRESULT& result);
    bool HandleTextCharacter(WPARAM& wParam, LRESULT& result);
    bool ApplyCaretMove(bool& shift, size_t& before);
    void DrawTextLayout(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, float& size, D2D1_MATRIX_3X2_F& transform,
        auto& brush, auto& layout);
    std::optional<bool> HandleTextInput(UINT& message, HWND& window, WPARAM& wParam, LPARAM& lParam, LRESULT& result);
    bool EditSelection(auto& window, auto& wParam, auto& control);
};

}  // namespace otb
