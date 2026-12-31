//! Makes the screens darker than their own brightness goes: one black, see-through window over everything, which no press
//! reaches and no picture of the screen shows.

use crate::files::{alone, aside};
use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicIsize, Ordering};
use windows::core::w;
use windows::Win32::Foundation::{COLORREF, HWND, LPARAM, LRESULT, WPARAM};
use windows::Win32::Graphics::Gdi::{GetStockObject, BLACK_BRUSH, HBRUSH};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::WindowsAndMessaging::*;

static SHOWN: AtomicIsize = AtomicIsize::new(0);
static WANTED: AtomicI32 = AtomicI32::new(0);
const AGAIN: u32 = WM_APP + 1;
const ABOVE: usize = 1;

/// Never so dark that nothing can be found.
fn alpha(hundredths: i32) -> u8 {
    (hundredths.clamp(0, 70) * 255 / 100) as u8
}

unsafe fn lay(window: HWND) {
    let _ = SetLayeredWindowAttributes(window, COLORREF(0), alpha(WANTED.load(Ordering::Acquire)), LWA_ALPHA);
    let (x, y) = (GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN));
    let (width, height) = (GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
    let _ = SetWindowPos(window, Some(HWND_TOPMOST), x, y, width, height, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
}

unsafe extern "system" fn procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    match message {
        WM_CLOSE => PostQuitMessage(0),
        AGAIN | WM_DISPLAYCHANGE => lay(window),
        // Menus and panels that come on top later would shine out.
        WM_TIMER => {
            let _ = SetWindowPos(window, Some(HWND_TOPMOST), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

fn live() -> bool {
    unsafe {
        let Ok(instance) = GetModuleHandleW(None) else { return false };
        let class = WNDCLASSW { lpfnWndProc: Some(procedure), hInstance: instance.into(), hbrBackground: HBRUSH(GetStockObject(BLACK_BRUSH).0), lpszClassName: w!("OneTaskBar.Native.Darker"), ..Default::default() };
        RegisterClassW(&class);
        let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let Ok(window) = CreateWindowExW(style, class.lpszClassName, w!("One TaskBar"), WS_POPUP, 0, 0, 1, 1, None, None, Some(instance.into()), None) else { return false };
        let _ = SetWindowDisplayAffinity(window, WDA_EXCLUDEFROMCAPTURE);
        lay(window);
        SetTimer(Some(window), ABOVE, 1000, None);
        SHOWN.store(window.0 as isize, Ordering::Release);
        // Turned off while this was starting: the request to close found no window.
        if WANTED.load(Ordering::Acquire) != 0 {
            let mut message = MSG::default();
            while GetMessageW(&mut message, None, 0, 0).0 > 0 {
                DispatchMessageW(&message);
            }
        }
        SHOWN.store(0, Ordering::Release);
        let _ = DestroyWindow(window);
        true
    }
}

/// How much darker, in hundredths, 0 for off.
#[no_mangle]
pub extern "C" fn otb_darker_set(hundredths: i32) {
    let wanted = hundredths.max(0);
    let before = WANTED.swap(wanted, Ordering::AcqRel);
    if before == wanted {
        return;
    }
    let window = SHOWN.load(Ordering::Acquire);
    if window != 0 {
        let _ = unsafe { PostMessageW(Some(HWND(window as *mut c_void)), if wanted == 0 { WM_CLOSE } else { AGAIN }, WPARAM(0), LPARAM(0)) };
    }
    if before != 0 || wanted == 0 {
        return;
    }
    if !aside("darker", || {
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

/// For the checks.
#[no_mangle]
pub extern "C" fn otb_darker_window() -> *mut c_void {
    SHOWN.load(Ordering::Acquire) as *mut c_void
}

#[cfg(test)]
mod tests {
    #[test]
    fn never_black() {
        assert_eq!((super::alpha(-5), super::alpha(20), super::alpha(100)), (0, 51, 178));
    }
}
