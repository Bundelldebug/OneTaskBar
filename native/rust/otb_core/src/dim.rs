//! Darkens everything behind the window in use. One black, see-through window that no press reaches lies right below it
//! and follows when another window comes to the front.

use crate::files::{alone, aside};
use crate::window_ops::{class_of, Window};
use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicIsize, Ordering};
use windows::core::w;
use windows::Win32::Foundation::{COLORREF, HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows::Win32::Graphics::Gdi::{GetMonitorInfoW, GetStockObject, MonitorFromWindow, BLACK_BRUSH, HBRUSH, MONITORINFO, MONITOR_DEFAULTTONEAREST};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::Accessibility::{SetWinEventHook, UnhookWinEvent, HWINEVENTHOOK};
use windows::Win32::UI::WindowsAndMessaging::*;

static SHOWN: AtomicIsize = AtomicIsize::new(0);
/// How dark, in hundredths; 0 when it is off.
static WANTED: AtomicI32 = AtomicI32::new(0);
const AGAIN: u32 = WM_APP + 1;

#[derive(Clone, Copy, PartialEq, Debug)]
enum Front {
    /// Darken behind it.
    Under,
    /// The desktop, or a window that covers the screen: nothing to darken.
    Clear,
    /// One of this app's panels or Windows' own bars: the window before it is still the one in use.
    Same,
}

fn judge(class: &str, own: bool, covers: bool) -> Front {
    match class {
        "" | "Progman" | "WorkerW" => Front::Clear,
        _ if own => Front::Same,
        "Shell_TrayWnd" | "Shell_SecondaryTrayWnd" | "XamlExplorerHostIslandWindow" | "ForegroundStaging" | "Windows.UI.Core.CoreWindow" | "TopLevelWindowForOverflowXamlIsland" => Front::Same,
        _ if covers => Front::Clear,
        _ => Front::Under,
    }
}

unsafe fn look(front: HWND, probing: bool) -> Front {
    if front.is_invalid() {
        return Front::Same;
    }
    let mut process = 0;
    GetWindowThreadProcessId(front, Some(&mut process));
    let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    let mut at = RECT::default();
    let measured = GetWindowRect(front, &mut at).is_ok() && GetMonitorInfoW(MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST), &mut info).as_bool();
    let screen = info.rcMonitor;
    let covers = measured && !IsZoomed(front).as_bool() && at.left <= screen.left && at.top <= screen.top && at.right >= screen.right && at.bottom >= screen.bottom;
    judge(&class_of(front), process == std::process::id() && !probing, covers)
}

unsafe fn follow(shade: HWND, front: HWND, probing: bool) {
    match look(front, probing) {
        Front::Same => {}
        Front::Clear => {
            let _ = ShowWindow(shade, SW_HIDE);
        }
        Front::Under => {
            // Below a window that is always on top it would be on top itself, over the others' menus.
            let above = GetWindowLongPtrW(front, GWL_EXSTYLE) as u32 & WS_EX_TOPMOST.0 != 0;
            let (x, y) = (GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN));
            let (width, height) = (GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
            let after = if above { HWND_TOP } else { front };
            let _ = SetWindowPos(shade, Some(after), x, y, width, height, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
    }
}

unsafe extern "system" fn came(_: HWINEVENTHOOK, _: u32, window: HWND, object: i32, _: i32, _: u32, _: u32) {
    let shade = SHOWN.load(Ordering::Acquire);
    if shade != 0 && object == 0 && window == GetForegroundWindow() {
        follow(HWND(shade as *mut c_void), window, false);
    }
}

unsafe extern "system" fn procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    match message {
        WM_CLOSE => PostQuitMessage(0),
        AGAIN => {
            let _ = SetLayeredWindowAttributes(window, COLORREF(0), alpha(WANTED.load(Ordering::Acquire)), LWA_ALPHA);
            let named = HWND(l.0 as *mut c_void);
            follow(window, if named.is_invalid() { GetForegroundWindow() } else { named }, !named.is_invalid());
        }
        WM_DISPLAYCHANGE => follow(window, GetForegroundWindow(), false),
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

fn alpha(hundredths: i32) -> u8 {
    (hundredths.clamp(0, 90) * 255 / 100) as u8
}

fn live() -> bool {
    unsafe {
        let Ok(instance) = GetModuleHandleW(None) else { return false };
        let class = WNDCLASSW { lpfnWndProc: Some(procedure), hInstance: instance.into(), hbrBackground: HBRUSH(GetStockObject(BLACK_BRUSH).0), lpszClassName: w!("OneTaskBar.Native.Shade"), ..Default::default() };
        RegisterClassW(&class);
        let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let Ok(window) = CreateWindowExW(style, class.lpszClassName, w!("One TaskBar"), WS_POPUP, 0, 0, 1, 1, None, None, Some(instance.into()), None) else { return false };
        SHOWN.store(window.0 as isize, Ordering::Release);
        let _ = SetLayeredWindowAttributes(window, COLORREF(0), alpha(WANTED.load(Ordering::Acquire)), LWA_ALPHA);
        let hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, None, Some(came), 0, 0, WINEVENT_OUTOFCONTEXT);
        follow(window, GetForegroundWindow(), false);
        // Turned off while this was starting: the request to close found no window.
        if WANTED.load(Ordering::Acquire) != 0 {
            let mut message = MSG::default();
            while GetMessageW(&mut message, None, 0, 0).0 > 0 {
                DispatchMessageW(&message);
            }
        }
        if !hook.is_invalid() {
            let _ = UnhookWinEvent(hook);
        }
        SHOWN.store(0, Ordering::Release);
        let _ = DestroyWindow(window);
        true
    }
}

/// How dark, in hundredths, 0 for off.
#[no_mangle]
pub extern "C" fn otb_dim_set(hundredths: i32) {
    let before = WANTED.swap(hundredths.max(0), Ordering::AcqRel);
    let window = SHOWN.load(Ordering::Acquire);
    if hundredths <= 0 {
        if window != 0 {
            let _ = unsafe { PostMessageW(Some(HWND(window as *mut c_void)), WM_CLOSE, WPARAM(0), LPARAM(0)) };
        }
        return;
    }
    if before == hundredths && window != 0 {
        return;
    }
    if before > 0 {
        if window != 0 {
            let _ = unsafe { PostMessageW(Some(HWND(window as *mut c_void)), AGAIN, WPARAM(0), LPARAM(0)) };
        }
        return;
    }
    if !aside("shade", || {
        // An earlier one may still be ending; one that found itself wanted again goes on instead.
        static GOING: AtomicBool = AtomicBool::new(false);
        alone(&GOING, || {
            while WANTED.load(Ordering::Acquire) != 0 {
                if !live() {
                    WANTED.store(0, Ordering::Release);
                    break;
                }
            }
        });
    }) {
        WANTED.store(0, Ordering::Release);
    }
}

/// For the checks: the dark window, laid below `front` when one is given.
#[no_mangle]
pub extern "C" fn otb_dim_window(front: Window) -> *mut c_void {
    let window = SHOWN.load(Ordering::Acquire) as *mut c_void;
    if !window.is_null() && !front.is_null() {
        unsafe { SendMessageW(HWND(window), AGAIN, None, Some(LPARAM(front as isize))) };
    }
    window
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn what_is_in_front() {
        assert_eq!(judge("Notepad", false, false), Front::Under);
        assert_eq!(judge("UnrealWindow", false, true), Front::Clear);
        assert_eq!(judge("Progman", false, true), Front::Clear);
        assert_eq!(judge("OneTaskBar.Native.Surface", true, false), Front::Same);
        assert_eq!(judge("Shell_TrayWnd", false, false), Front::Same);
        assert_eq!((alpha(0), alpha(45), alpha(400)), (0, 114, 229));
    }
}
