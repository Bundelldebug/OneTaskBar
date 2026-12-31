//! Windows' tooltips in the app's look: its own colours, margins and rounded corners. The interface thread only.

use crate::ffi::{slice, terminated};
use core::ffi::c_void;
use std::cell::{Cell, RefCell};
use windows::core::{w, PCWSTR, PWSTR};
use windows::Win32::Foundation::{COLORREF, HANDLE, HWND, LPARAM, POINT, RECT, WPARAM};
use windows::Win32::Graphics::Dwm::{DwmSetWindowAttribute, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUNDSMALL};
use windows::Win32::Graphics::Gdi::{
    CreateFontW, GetMonitorInfoW, MonitorFromPoint, CLEARTYPE_QUALITY, CLIP_DEFAULT_PRECIS, DEFAULT_CHARSET, FW_NORMAL, MONITORINFO, MONITOR_DEFAULTTONEAREST,
    OUT_DEFAULT_PRECIS,
};
use windows::Win32::UI::Controls::{
    InitCommonControlsEx, SetWindowTheme, ICC_WIN95_CLASSES, INITCOMMONCONTROLSEX, TOOLTIPS_CLASSW, TTF_ABSOLUTE, TTF_TRACK, TTM_ADDTOOLW, TTM_SETMARGIN, TTM_SETMAXTIPWIDTH,
    TTM_SETTIPBKCOLOR, TTM_SETTIPTEXTCOLOR, TTM_TRACKACTIVATE, TTM_TRACKPOSITION, TTM_UPDATETIPTEXTW, TTS_ALWAYSTIP, TTS_NOPREFIX, TTTOOLINFOW,
};
use windows::Win32::UI::HiDpi::GetDpiForWindow;
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DestroyWindow, GetCursorPos, GetPropW, GetWindowLongPtrW, GetWindowRect, IsWindow, SendMessageW, SetPropW, SetWindowLongPtrW, SetWindowPos, GWL_STYLE,
    SWP_FRAMECHANGED, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SWP_NOZORDER, WINDOW_STYLE, WM_SETFONT, WS_BORDER, WS_EX_TOPMOST, WS_EX_TRANSPARENT, WS_POPUP,
};

/// Colours as 0x00BBGGRR (COLORREF).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct OtbTipLook {
    back: u32,
    ink: u32,
}

thread_local! {
    // Keep one HFONT per DPI on this thread so another tooltip window on a different-DPI monitor never loses its font.
    static FONTS: RefCell<Vec<(u32, isize)>> = const { RefCell::new(Vec::new()) };
    static SHOWN: Cell<(isize, isize)> = const { Cell::new((0, 0)) }; // the tooltip and the window it belongs to
}

unsafe fn send(tip: HWND, message: u32, w: usize, l: isize) {
    SendMessageW(tip, message, Some(WPARAM(w)), Some(LPARAM(l)));
}

/// The font for a monitor's scale, kept per DPI so tooltips across mixed-DPI monitors stay valid.
unsafe fn font(dpi: u32) -> isize {
    if let Some((_, kept)) = FONTS.with(|fonts| fonts.borrow().iter().copied().find(|(d, _)| *d == dpi)) {
        return kept;
    }
    let made = CreateFontW(
        -(12 * dpi as i32 / 96), 0, 0, 0, FW_NORMAL.0 as i32, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, w!("Malgun Gothic"),
    );
    let handle = made.0 as isize;
    if handle != 0 {
        FONTS.with(|fonts| fonts.borrow_mut().push((dpi, handle)));
    }
    handle
}

unsafe fn style(tip: HWND, look: OtbTipLook) {
    const STYLED: PCWSTR = w!("OneTaskBar.TipStyle");
    if GetPropW(tip, STYLED).is_invalid() {
        // Once: the colours below count only without the system theme.
        let _ = SetWindowTheme(tip, w!(""), w!(""));
        let _ = SetPropW(tip, STYLED, Some(HANDLE(1 as *mut c_void)));
        SetWindowLongPtrW(tip, GWL_STYLE, GetWindowLongPtrW(tip, GWL_STYLE) & !(WS_BORDER.0 as isize));
        let _ = SetWindowPos(tip, None, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        let corner = DWMWCP_ROUNDSMALL;
        let _ = DwmSetWindowAttribute(tip, DWMWA_WINDOW_CORNER_PREFERENCE, &corner as *const _ as *const _, size_of_val(&corner) as u32);
    }
    let dpi = GetDpiForWindow(tip).max(96);
    let edge = |dips: i32| dips * dpi as i32 / 96;
    send(tip, TTM_SETTIPBKCOLOR, COLORREF(look.back).0 as usize, 0);
    send(tip, TTM_SETTIPTEXTCOLOR, COLORREF(look.ink).0 as usize, 0);
    send(tip, WM_SETFONT, font(dpi) as usize, 0);
    let margin = RECT { left: edge(8), top: edge(5), right: edge(8), bottom: edge(5) };
    send(tip, TTM_SETMARGIN, 0, &margin as *const _ as isize);
}

/// Dresses a tooltip of the caller's. Before each showing, since the light or dark mode and the monitor can have changed.
///
/// # Safety
/// `tip` is a tooltip window of this thread, or null.
#[no_mangle]
pub unsafe extern "C" fn otb_tip_style(tip: *mut c_void, look: OtbTipLook) {
    if !tip.is_null() {
        style(HWND(tip), look);
    }
}

unsafe fn create(owner: HWND) -> Option<HWND> {
    let controls = INITCOMMONCONTROLSEX { dwSize: size_of::<INITCOMMONCONTROLSEX>() as u32, dwICC: ICC_WIN95_CLASSES };
    let _ = InitCommonControlsEx(&controls);
    let look = WS_POPUP | WINDOW_STYLE(TTS_NOPREFIX | TTS_ALWAYSTIP);
    CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, PCWSTR::null(), look, 0, 0, 0, 0, Some(owner), None, None, None).ok()
}

fn tool(owner: HWND, text: &mut [u16]) -> TTTOOLINFOW {
    TTTOOLINFOW { cbSize: size_of::<TTTOOLINFOW>() as u32, uFlags: TTF_TRACK | TTF_ABSOLUTE, hwnd: owner, lpszText: PWSTR(text.as_mut_ptr()), ..Default::default() }
}

/// Shows the app's one tooltip of this kind beside the pointer, wrapped to a readable width: above it, or below where
/// there is no room. It belongs to `owner` and goes with it.
///
/// # Safety
/// `owner` is a window of this thread; `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_tip_show(owner: *mut c_void, text: *const u16, len: usize, look: OtbTipLook) -> *mut c_void {
    let owner = HWND(owner);
    let (kept, kept_owner) = SHOWN.get();
    let mut tip = HWND(kept as *mut c_void);
    if kept != 0 && (kept_owner != owner.0 as isize || !IsWindow(Some(tip)).as_bool()) {
        let _ = DestroyWindow(tip);
        tip = HWND::default();
    }
    let mut words = terminated(slice(text, len));
    let info = tool(owner, &mut words);
    if tip.is_invalid() {
        let Some(made) = create(owner) else {
            SHOWN.set((0, 0));
            return core::ptr::null_mut();
        };
        tip = made;
        send(tip, TTM_ADDTOOLW, 0, &info as *const _ as isize);
    }
    SHOWN.set((tip.0 as isize, owner.0 as isize));
    let dpi = GetDpiForWindow(owner).max(96) as i32;
    style(tip, look);
    send(tip, TTM_SETMAXTIPWIDTH, 0, (420 * dpi / 96) as isize);
    send(tip, TTM_UPDATETIPTEXTW, 0, &info as *const _ as isize);
    let mut pointer = POINT::default();
    let _ = GetCursorPos(&mut pointer);
    // Out of sight until its size is known.
    send(tip, TTM_TRACKPOSITION, 0, pack(-32000, -32000));
    send(tip, TTM_TRACKACTIVATE, 1, &info as *const _ as isize);
    let (mut size, mut screen) = (RECT::default(), MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() });
    let _ = GetWindowRect(tip, &mut size);
    let (wide, high) = (size.right - size.left, size.bottom - size.top);
    let (mut x, mut y) = (pointer.x - wide / 2, pointer.y - high - 10);
    if GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST), &mut screen).as_bool() {
        let edge = screen.rcMonitor;
        x = x.min(edge.right - wide - 8).max(edge.left + 8);
        if y < edge.top + 8 {
            y = pointer.y + 22;
        }
    }
    send(tip, TTM_TRACKPOSITION, 0, pack(x, y));
    tip.0
}

fn pack(x: i32, y: i32) -> isize {
    (u32::from(x as i16 as u16) | u32::from(y as i16 as u16) << 16) as i32 as isize
}

/// Hides it when it belongs to `owner`.
///
/// # Safety
/// On the thread that showed it.
#[no_mangle]
pub unsafe extern "C" fn otb_tip_hide(owner: *mut c_void) {
    let (tip, kept_owner) = SHOWN.get();
    if tip != 0 && kept_owner == owner as isize {
        let mut none = [0u16];
        let info = tool(HWND(owner), &mut none);
        send(HWND(tip as *mut c_void), TTM_TRACKACTIVATE, 0, &info as *const _ as isize);
    }
}
