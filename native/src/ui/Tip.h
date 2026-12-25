#pragma once
#include <windows.h>

#include <string>

#include "core/RustFeatures.h"
#include "ui/Style.h"

// The app's tooltips (native/rust/otb_core/src/tips.rs) in the colours of its menus.
namespace otb::ui {

inline OtbTipLook TipLook() {
    return style::Dark() ? OtbTipLook{RGB(0x34, 0x37, 0x3C), RGB(0xF4, 0xF6, 0xF8)} : OtbTipLook{RGB(0xFA, 0xFB, 0xFC), RGB(0x1B, 0x1E, 0x22)};
}

// Before each showing of a tooltip the caller keeps itself.
inline void StyleTip(HWND tip) { otb_tip_style(tip, TipLook()); }

// The one tooltip beside the pointer.
inline void ShowTip(HWND owner, const std::wstring& text) {
    if (!text.empty()) otb_tip_show(owner, text.data(), text.size(), TipLook());
}
inline void HideTip(HWND owner) { otb_tip_hide(owner); }

}  // namespace otb::ui
