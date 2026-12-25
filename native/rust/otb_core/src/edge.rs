//! A coloured edge round the window in use, drawn by Windows itself. It follows the front window; the one before gets
//! its own edge back.

use crate::files::{alone, aside};
use crate::window_ops::{class_of, Window};
use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicIsize, AtomicU32, Ordering};
use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
use windows::Win32::Graphics::Dwm::{DwmSetWindowAttribute, DWMWA_BORDER_COLOR};
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::Accessibility::{SetWinEventHook, UnhookWinEvent, HWINEVENTHOOK};
use windows::Win32::UI::WindowsAndMessaging::*;

const USUAL: u32 = 0xFFFF_FFFF;
static WANTED: AtomicBool = AtomicBool::new(false);
static COLOUR: AtomicU32 = AtomicU32::new(0);
static THREAD: AtomicU32 = AtomicU32::new(0);
/// The window that has the edge.
static LAST: AtomicIsize = AtomicIsize::new(0);

unsafe fn paint(window: isize, colour: u32) -> bool {
    window != 0 && DwmSetWindowAttribute(HWND(window as *mut c_void), DWMWA_BORDER_COLOR, &colour as *const _ as *const c_void, 4).is_ok()
}

fn theirs(class: &str, own: bool, caption: bool) -> bool {
    !own && caption && !["Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd", "XamlExplorerHostIslandWindow", "Windows.UI.Core.CoreWindow"].contains(&class)
}

unsafe fn follow(window: HWND, probing: bool) {
    let mut process = 0;
    GetWindowThreadProcessId(window, Some(&mut process));
    let caption = GetWindowLongPtrW(window, GWL_STYLE) as u32 & WS_THICKFRAME.0 != 0 || GetWindowLongPtrW(window, GWL_STYLE) as u32 & WS_CAPTION.0 == WS_CAPTION.0;
    if !theirs(&class_of(window), process == std::process::id() && !probing, caption) {
        return;
    }
    let before = LAST.swap(window.0 as isize, Ordering::AcqRel);
    if before != window.0 as isize {
        paint(before, USUAL);
    }
    paint(window.0 as isize, COLOUR.load(Ordering::Acquire));
}

unsafe extern "system" fn came(_: HWINEVENTHOOK, _: u32, window: HWND, object: i32, _: i32, _: u32, _: u32) {
    if object == 0 && WANTED.load(Ordering::Acquire) && window == GetForegroundWindow() {
        follow(window, false);
    }
}

fn live() {
    unsafe {
        // Makes the thread's queue, so that the word to end reaches it.
        let mut message = MSG::default();
        let _ = PeekMessageW(&mut message, None, WM_USER, WM_USER, PM_NOREMOVE);
        THREAD.store(GetCurrentThreadId(), Ordering::Release);
        let hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, None, Some(came), 0, 0, WINEVENT_OUTOFCONTEXT);
        follow(GetForegroundWindow(), false);
        while WANTED.load(Ordering::Acquire) && GetMessageW(&mut message, None, 0, 0).0 > 0 {
            DispatchMessageW(&message);
        }
        THREAD.store(0, Ordering::Release);
        if !hook.is_invalid() {
            let _ = UnhookWinEvent(hook);
        }
        paint(LAST.swap(0, Ordering::AcqRel), USUAL);
    }
}

/// `colour` as 0xRRGGBB. Off gives the window its own edge back before it returns: the app may be ending.
#[no_mangle]
pub extern "C" fn otb_edge_set(wanted: bool, colour: u32) {
    let colour = (colour & 0xFF) << 16 | colour & 0xFF00 | colour >> 16 & 0xFF;
    let changed = COLOUR.swap(colour, Ordering::AcqRel) != colour;
    let before = WANTED.swap(wanted, Ordering::AcqRel);
    if !wanted {
        if before {
            unsafe { paint(LAST.swap(0, Ordering::AcqRel), USUAL) };
            let thread = THREAD.load(Ordering::Acquire);
            if thread != 0 {
                let _ = unsafe { PostThreadMessageW(thread, WM_QUIT, WPARAM(0), LPARAM(0)) };
            }
        }
    } else if before {
        if changed {
            unsafe { paint(LAST.load(Ordering::Acquire), colour) };
        }
    } else {
        aside("window edge", || {
            static GOING: AtomicBool = AtomicBool::new(false);
            alone(&GOING, || {
                if WANTED.load(Ordering::Acquire) {
                    live();
                }
            });
        });
    }
}

/// For the checks: as if `window` came to the front; the window with the edge.
///
/// # Safety
/// `window` is a window or null.
#[no_mangle]
pub unsafe extern "C" fn otb_edge_probe(window: Window) -> *mut c_void {
    if !window.is_null() {
        follow(HWND(window), true);
    }
    LAST.load(Ordering::Acquire) as *mut c_void
}

#[cfg(test)]
mod tests {
    #[test]
    fn other_programs_only() {
        assert!(super::theirs("Notepad", false, true));
        assert!(!super::theirs("Notepad", true, true) && !super::theirs("Progman", false, true) && !super::theirs("Splash", false, false));
    }
}
