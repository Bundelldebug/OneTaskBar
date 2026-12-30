#include "launcher/FolderName.h"
#include "gfx/Colours.h"

#include "ui/Material.h"

namespace otb {

namespace {
constexpr UINT_PTR kBlinkTimer = 78;
}

FolderName::FolderName() : field(48) {
    field.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    field.redraw = [this] {
        if (redraw) redraw();
    };
}

void FolderName::Show(const std::wstring& folder, const std::wstring& name) {
    key = folder;
    shownName = name;
    field.SetText(name);
}

void FolderName::Edit(HWND window) {
    if (key.empty()) return;
    field.Focus(window, true);
    field.SelectAll();
    SetTimer(window, kBlinkTimer, TextField::BlinkMilliseconds(), nullptr);
}

void FolderName::Commit(HWND window) {
    if (!field.Focused()) return;
    field.Focus(window, false);
    KillTimer(window, kBlinkTimer);
    std::wstring typed = field.Committed();
    if (!key.empty() && typed != shownName && rename) rename(key, typed);
}

void FolderName::Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& box, bool darkText) {
    // Padding 6,7 inside the TextBox.
    D2D1_COLOR_F ink = darkText ? D2D1::ColorF(colour::kSheetInk) : material::Text();
    D2D1_COLOR_F soft = darkText ? ink : material::Muted();
    if (darkText) soft.a *= .58f;
    field.Draw(context, D2D1::RectF(box.left + 6, box.top, box.right - 6, box.bottom), 18, ink, L"", soft);
}

bool FolderName::Message(HWND window, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_TIMER && w == kBlinkTimer) {
        if (field.Focused() && redraw) redraw();
        else KillTimer(window, kBlinkTimer);
        return true;
    }
    if (!field.Focused()) return false;
    if (message == WM_KEYDOWN && w == VK_RETURN) {
        Commit(window);
        result = 0;
        return true;
    }
    return field.Message(window, message, w, l, result);
}

}  // namespace otb
