#include "ui/TextField.h"
#include "gfx/Colours.h"
#include "ui/Loc.h"

#include <imm.h>

#include <algorithm>
#include <vector>

#include "ui/Text.h"

namespace otb {

UINT TextField::BlinkMilliseconds() {
    UINT blink = GetCaretBlinkTime();
    return blink == INFINITE || blink == 0 ? 530 : blink;
}

bool TextField::CaretOn() const {
    if (!focused) return false;
    return ((GetTickCount64() - blinkStart) / BlinkMilliseconds()) % 2 == 0;
}

std::wstring TextField::Shown() const {
    if (composition.empty()) return text;
    std::wstring shown = text;
    shown.insert(std::min(caret, shown.size()), composition);
    return shown;
}

void TextField::SetText(const std::wstring& value) {
    text = value.substr(0, limit);
    composition.clear();
    caret = anchor = text.size();
    Changed();
}

void TextField::Focus(HWND window, bool value) {
    focused = value;
    blinkStart = GetTickCount64();
    if (!value && !composition.empty()) {
        // Leaving with a syllable half typed keeps it, as a WPF TextBox does.
        HIMC context = ImmGetContext(window);
        if (context) {
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
            ImmReleaseContext(window, context);
        }
    }
    if (redraw) redraw();
}

void TextField::Changed() {
    blinkStart = GetTickCount64();
    if (changed) changed();
    if (redraw) redraw();
}

void TextField::EraseSelection() {
    if (!HasSelection()) return;
    size_t from = std::min(caret, anchor), to = std::max(caret, anchor);
    text.erase(from, to - from);
    caret = anchor = from;
}

void TextField::Insert(const std::wstring& value) {
    EraseSelection();
    std::wstring clean;
    for (wchar_t c : value)
        if (c >= 0x20 && c != 0x7F) clean += c;
    size_t room = limit > text.size() ? limit - text.size() : 0;
    clean = clean.substr(0, room);
    text.insert(caret, clean);
    caret += clean.size();
    anchor = caret;
}

void TextField::Copy(HWND window, bool cut) {
    if (!HasSelection() || masked) return;  // a password is never copied
    size_t from = std::min(caret, anchor), to = std::max(caret, anchor);
    std::wstring part = text.substr(from, to - from);
    if (OpenClipboard(window)) {
        EmptyClipboard();
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (part.size() + 1) * sizeof(wchar_t));
        if (memory) {
            std::copy(part.c_str(), part.c_str() + part.size() + 1, static_cast<wchar_t*>(GlobalLock(memory)));
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
        }
        CloseClipboard();
    }
    if (cut) {
        EraseSelection();
        Changed();
    }
}

void TextField::Paste(HWND window) {
    if (!OpenClipboard(window)) return;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t* value = static_cast<const wchar_t*>(GlobalLock(data));
        if (value) {
            // One line: line breaks become spaces.
            std::wstring line = value;
            std::replace(line.begin(), line.end(), L'\r', L' ');
            std::replace(line.begin(), line.end(), L'\n', L' ');
            GlobalUnlock(data);
            Insert(line);
        }
    }
    CloseClipboard();
    Changed();
}

void TextField::PlaceCandidates(HWND window) {
    HIMC context = ImmGetContext(window);
    if (!context) return;
    POINT at{LONG(caretPoint.x * drawScale), LONG((caretPoint.y + caretHeight) * drawScale)};
    COMPOSITIONFORM form{CFS_POINT, at, {}};
    ImmSetCompositionWindow(context, &form);
    CANDIDATEFORM candidate{0, CFS_CANDIDATEPOS, at, {}};
    ImmSetCandidateWindow(context, &candidate);
    ImmReleaseContext(window, context);
}

bool TextField::HandleComposition(HWND& window, LPARAM& lParam, LRESULT& result) {
    HIMC context = ImmGetContext(window);
    if (!context) return false;
    if (lParam & GCS_RESULTSTR) {
        LONG bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
        std::wstring value(std::max<LONG>(0, bytes) / sizeof(wchar_t), L'\0');
        if (bytes > 0) ImmGetCompositionStringW(context, GCS_RESULTSTR, value.data(), bytes);
        composition.clear();
        Insert(value);
    }
    if (lParam & GCS_COMPSTR) {
        LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
        std::wstring value(std::max<LONG>(0, bytes) / sizeof(wchar_t), L'\0');
        if (bytes > 0) ImmGetCompositionStringW(context, GCS_COMPSTR, value.data(), bytes);
        if (!value.empty()) EraseSelection();
        composition = value;
    }
    ImmReleaseContext(window, context);
    PlaceCandidates(window);
    Changed();
    result = 0;
    return true;
}

bool TextField::HandleTextCharacter(WPARAM& wParam, LRESULT& result) {
    wchar_t c = wchar_t(wParam);
    if (c < 0x20 || c == 0x7F) return c == 0x01 || c == 0x03 || c == 0x16 || c == 0x18 || c == 0x08;  // handled in WM_KEYDOWN
    Insert(std::wstring(1, c));
    Changed();
    result = 0;
    return true;
}

bool TextField::ApplyCaretMove(bool& shift, size_t& before) {
    if (!shift) anchor = caret;
    (void)before;
    blinkStart = GetTickCount64();
    if (redraw) redraw();
    return true;
}

std::optional<bool> TextField::HandleTextInput(UINT& message, HWND& window, WPARAM& wParam, LPARAM& lParam, LRESULT& result) {
    switch (message) {
    case WM_IME_STARTCOMPOSITION:
        PlaceCandidates(window);
        result = 0;
        return true;  // no default composition window: the text is drawn in the field
    case WM_IME_COMPOSITION: {
        return HandleComposition(window, lParam, result);
    }
    case WM_IME_ENDCOMPOSITION:
        if (!composition.empty()) {
            composition.clear();
            Changed();
        }
        result = 0;
        return true;
    case WM_IME_CHAR:
        result = 0;
        return true;  // already taken from GCS_RESULTSTR
    case WM_CHAR: {
        return HandleTextCharacter(wParam, result);
    }
    }
    return std::nullopt;
}

bool TextField::EditSelection(auto& window, auto& wParam, auto& control) {
    switch (wParam) {
    case VK_BACK:
        if (HasSelection()) EraseSelection();
        else if (caret > 0) {
            text.erase(--caret, 1);
            anchor = caret;
        }
        Changed();
        return true;
    case VK_DELETE:
        if (HasSelection()) EraseSelection();
        else if (caret < text.size()) text.erase(caret, 1);
        anchor = caret;
        Changed();
        return true;
    case 'A':
        if (!control) return false;
        anchor = 0;
        caret = text.size();
        if (redraw) redraw();
        return true;
    case 'C':
    case 'X':
        if (!control) return false;
        Copy(window, wParam == 'X');
        return true;
    case 'V':
        if (!control) return false;
        Paste(window);
        return true;
    default:
        return false;
    }
}

bool TextField::Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!focused) return false;
    bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0;
    if (auto handled = HandleTextInput(message, window, w, l, result)) return *handled;
    switch (message) {
    case WM_KEYDOWN: {
        if (!composition.empty()) return false;  // the IME owns the keys while composing
        size_t before = caret;
        switch (w) {
        case VK_LEFT:
            if (HasSelection() && !shift) caret = std::min(caret, anchor);
            else if (caret > 0) --caret;
            break;
        case VK_RIGHT:
            if (HasSelection() && !shift) caret = std::max(caret, anchor);
            else if (caret < text.size()) ++caret;
            break;
        case VK_HOME:
            caret = 0;
            break;
        case VK_END:
            caret = text.size();
            break;
        default: return EditSelection(window, w, control);
        }
        return ApplyCaretMove(shift, before);
    }
    default:
        return false;
    }
}

void TextField::DrawTextLayout(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, float& size,
    D2D1_MATRIX_3X2_F& transform, auto& brush, auto& layout) {
    if (!layout) {
        context->PopAxisAlignedClip();
        return;
    }
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    size_t caretIndex = caret + composition.size();
    // Keep the caret in view: scroll the text left when it runs past the box.
    FLOAT caretX = 0, caretY = 0;
    DWRITE_HIT_TEST_METRICS hit{};
    layout->HitTestTextPosition(UINT32(caretIndex), FALSE, &caretX, &caretY, &hit);
    float width = box.right - box.left, shift = std::max(0.f, caretX - (width - 4));
    float left = box.left - shift;
    if (!composition.empty()) {
        DWRITE_TEXT_RANGE range{UINT32(caret), UINT32(composition.size())};
        layout->SetUnderline(TRUE, range);
    }
    if (HasSelection() && composition.empty()) {
        size_t from = std::min(caret, anchor), to = std::max(caret, anchor);
        UINT32 count = 0;
        layout->HitTestTextRange(UINT32(from), UINT32(to - from), 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> ranges(count);
        if (count && SUCCEEDED(layout->HitTestTextRange(UINT32(from), UINT32(to - from), 0, 0, ranges.data(), count, &count))) {
            Com<ID2D1SolidColorBrush> selection;
            context->CreateSolidColorBrush(D2D1::ColorF(colour::kFieldFocus, .45f), selection.Put());
            for (const auto& r : ranges)
                context->FillRectangle(D2D1::RectF(left + r.left, box.top + r.top, left + r.left + r.width, box.top + r.top + r.height), selection.Get());
        }
    }
    context->DrawTextLayout(D2D1::Point2F(left, box.top), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    caretHeight = hit.height > 0 ? hit.height : size * 1.3f;
    caretPoint = D2D1::Point2F(transform._31 / drawScale + left + caretX, transform._32 / drawScale + box.top + hit.top);
    if (CaretOn()) {
        float x = left + caretX;
        context->FillRectangle(D2D1::RectF(x, box.top + hit.top, x + 1, box.top + hit.top + caretHeight), brush.Get());
    }
    context->PopAxisAlignedClip();
}

void TextField::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float size, D2D1_COLOR_F ink, const std::wstring& placeholder,
                     D2D1_COLOR_F placeholderInk) {
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    drawScale = transform._11 > 0 ? transform._11 : 1;
    auto* format = Text::Message(size, weight, Align::Leading);
    if (!format) return;
    std::wstring shown = Shown();
    if (masked) shown.assign(shown.size(), wchar_t(0x25CF));  // PasswordBox bullets
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(ink, brush.Put());
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    if (shown.empty() && !placeholder.empty()) {
        brush->SetColor(placeholderInk);
        const std::wstring& hint = loc::T(placeholder);
        context->DrawTextW(hint.c_str(), UINT32(hint.size()), format, box, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        brush->SetColor(ink);
    }
    Com<IDWriteTextLayout> layout;
    Graphics::Instance().Write()->CreateTextLayout(shown.c_str(), UINT32(shown.size()), format, 10000, box.bottom - box.top, layout.Put());
    return DrawTextLayout(context, box, size, transform, brush, layout);
}

}  // namespace otb
