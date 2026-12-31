//! A window's live picture in a small one of its own that stays on top: a film in a corner, a build one waits for.
//! Windows draws the picture; nothing is copied here. Drag to move, wheel for size, double click for the window itself.

use crate::files::aside;
use crate::pick::scale_at;
use crate::window_ops::{back_on_screen, otb_wheel_notches, Window};
use core::ffi::c_void;
use std::cell::RefCell;
use std::sync::atomic::{AtomicI32, AtomicIsize, Ordering};
use windows::core::w;
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, RECT, SIZE, WPARAM};
use windows::Win32::Graphics::Dwm::{
    DwmQueryThumbnailSourceSize, DwmRegisterThumbnail, DwmSetWindowAttribute, DwmUnregisterThumbnail, DwmUpdateThumbnailProperties, DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUND,
    DWM_THUMBNAIL_PROPERTIES, DWM_TNP_RECTDESTINATION, DWM_TNP_SOURCECLIENTAREAONLY, DWM_TNP_VISIBLE,
};
use windows::Win32::Graphics::Gdi::{GetStockObject, BLACK_BRUSH, HBRUSH};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::Input::KeyboardAndMouse::VK_ESCAPE;
use windows::Win32::UI::WindowsAndMessaging::*;

const MOST: i32 = 4;
static OPEN: AtomicI32 = AtomicI32::new(0);
static LAST: AtomicIsize = AtomicIsize::new(0);
const LOOK: usize = 1;

struct Mini {
    source: HWND,
    picture: isize,
    shape: SIZE, // of the source's inside
    width: i32,
    scale: f32,
    rest: i32,
}

/// The height that keeps the shape; within what is of use.
fn fitted(shape: SIZE, width: i32, scale: f32) -> (i32, i32) {
    let least = (120. * scale) as i32;
    let ratio = shape.cy.max(1) as f32 / shape.cx.max(1) as f32;
    // Neither side below the least one can take hold of, nor beyond three quarters of a large screen.
    let most = (1400. * scale) as i32;
    let width = width.clamp(least, most) as f32;
    let width = if width * ratio > most as f32 { most as f32 / ratio } else { width };
    (width.round() as i32, ((width * ratio).round() as i32).max(least / 3))
}

impl Mini {
    unsafe fn lay(&self, window: HWND) {
        let mut inside = RECT::default();
        let _ = GetClientRect(window, &mut inside);
        let how = DWM_THUMBNAIL_PROPERTIES {
            dwFlags: DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_SOURCECLIENTAREAONLY,
            rcDestination: inside,
            fVisible: true.into(),
            fSourceClientAreaOnly: true.into(),
            ..Default::default()
        };
        let _ = DwmUpdateThumbnailProperties(self.picture, &how);
    }

    /// The inside of the source, whose shape may have changed. None when it is gone.
    unsafe fn look(&self) -> Option<SIZE> {
        if !IsWindow(Some(self.source)).as_bool() {
            return None;
        }
        // On the taskbar it has no inside: the last shape stays.
        if IsIconic(self.source).as_bool() {
            return Some(self.shape);
        }
        let mut inside = RECT::default();
        GetClientRect(self.source, &mut inside).ok()?;
        Some(if inside.right > 0 && inside.bottom > 0 { SIZE { cx: inside.right, cy: inside.bottom } } else { self.shape })
    }
}

/// About its middle, as wide as wished. Computes layout under `cell`, drops the borrow before `SetWindowPos`, then updates the thumbnail.
unsafe fn resize_mini(cell: &RefCell<Mini>, window: HWND, width: i32) {
    let (next_w, next_h) = {
        let Ok(mut mini) = cell.try_borrow_mut() else { return };
        let (w, h) = fitted(mini.shape, width, mini.scale);
        mini.width = w;
        (w, h)
    };
    let mut at = RECT::default();
    let _ = GetWindowRect(window, &mut at);
    let _ = SetWindowPos(window, None, (at.left + at.right - next_w) / 2, (at.top + at.bottom - next_h) / 2, next_w, next_h, SWP_NOACTIVATE | SWP_NOZORDER);
    if let Ok(mini) = cell.try_borrow() {
        mini.lay(window);
    }
}

unsafe extern "system" fn procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    let Some(cell) = (GetWindowLongPtrW(window, GWLP_USERDATA) as *const RefCell<Mini>).as_ref() else { return DefWindowProcW(window, message, w, l) };
    match message {
        WM_NCHITTEST => return LRESULT(HTCAPTION as isize),
        WM_MOUSEWHEEL => {
            let target = cell.try_borrow_mut().ok().and_then(|mut mini| {
                let steps = otb_wheel_notches(&mut mini.rest, i32::from((w.0 >> 16) as u16 as i16));
                (steps != 0).then(|| (mini.width as f32 * 1.12f32.powi(steps)) as i32)
            });
            if let Some(width) = target {
                resize_mini(cell, window, width);
            }
        }
        WM_TIMER if w.0 == LOOK => {
            enum Step { None, Close, Resize(i32) }
            let step = cell.try_borrow_mut().ok().map_or(Step::None, |mut mini| match mini.look() {
                None => Step::Close,
                Some(shape) if shape != mini.shape => {
                    mini.shape = shape;
                    Step::Resize(mini.width)
                }
                Some(_) => Step::None,
            });
            match step {
                Step::Close => PostQuitMessage(0),
                Step::Resize(width) => resize_mini(cell, window, width),
                Step::None => {}
            }
        }
        WM_NCLBUTTONDBLCLK => {
            let source = cell.try_borrow().ok().map(|mini| mini.source);
            if let Some(source) = source {
                if IsIconic(source).as_bool() {
                    let _ = ShowWindowAsync(source, SW_RESTORE);
                }
                let _ = SetForegroundWindow(source);
            }
            PostQuitMessage(0);
        }
        WM_DISPLAYCHANGE => back_on_screen(window),
        WM_NCRBUTTONUP | WM_CLOSE => PostQuitMessage(0),
        WM_KEYDOWN if w.0 as u16 == VK_ESCAPE.0 => PostQuitMessage(0),
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

unsafe fn live(source: HWND) -> Option<()> {
    let instance = GetModuleHandleW(None).ok()?;
    let class = WNDCLASSW { lpfnWndProc: Some(procedure), hInstance: instance.into(), hCursor: LoadCursorW(None, IDC_SIZEALL).unwrap_or_default(), hbrBackground: HBRUSH(GetStockObject(BLACK_BRUSH).0), lpszClassName: w!("OneTaskBar.Native.Mini"), ..Default::default() };
    RegisterClassW(&class);
    let mut from = RECT::default();
    GetWindowRect(source, &mut from).ok()?;
    let (scale, work) = scale_at(windows::Win32::Foundation::POINT { x: (from.left + from.right) / 2, y: (from.top + from.bottom) / 2 });
    let window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, class.lpszClassName, w!("One TaskBar"), WS_POPUP, 0, 0, 10, 10, None, None, Some(instance.into()), None).ok()?;
    let round = DWMWCP_ROUND;
    let _ = DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &round as *const _ as *const c_void, size_of_val(&round) as u32);
    let Ok(picture) = DwmRegisterThumbnail(window, source) else {
        let _ = DestroyWindow(window);
        return None;
    };
    let mut mini = Box::new(Mini { source, picture, shape: SIZE { cx: 16, cy: 9 }, width: 0, scale, rest: 0 });
    // A window on the taskbar has only the picture Windows kept of it.
    let kept = DwmQueryThumbnailSourceSize(picture).unwrap_or(mini.shape);
    mini.shape = if IsIconic(source).as_bool() && kept.cx > 0 && kept.cy > 0 { kept } else { mini.look().unwrap_or(mini.shape) };
    let (width, height) = fitted(mini.shape, (380. * scale) as i32, scale);
    mini.width = width;
    // One above the other in the corner of the source's screen.
    let gap = (24. * scale) as i32;
    let before = OPEN.load(Ordering::Acquire) - 1;
    let top = (work.bottom - gap - height - before * (height + gap)).max(work.top + gap);
    let _ = SetWindowPos(window, Some(HWND_TOPMOST), work.right - gap - width, top, width, height, SWP_NOACTIVATE);
    let cell = Box::new(RefCell::new(*mini));
    SetWindowLongPtrW(window, GWLP_USERDATA, &*cell as *const RefCell<Mini> as isize);
    cell.borrow().lay(window);
    let _ = ShowWindow(window, SW_SHOWNA);
    SetTimer(Some(window), LOOK, 700, None);
    LAST.store(window.0 as isize, Ordering::Release);
    let mut message = MSG::default();
    while GetMessageW(&mut message, None, 0, 0).0 > 0 {
        DispatchMessageW(&message);
    }
    let _ = LAST.compare_exchange(window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    let _ = DwmUnregisterThumbnail(picture);
    let _ = DestroyWindow(window);
    Some(())
}

/// False when there are four already.
#[no_mangle]
pub extern "C" fn otb_mini_show(source: Window) -> bool {
    if OPEN.fetch_add(1, Ordering::AcqRel) >= MOST {
        OPEN.fetch_sub(1, Ordering::AcqRel);
        return false;
    }
    let source = source as isize;
    let started = aside("small view", move || {
        unsafe { live(HWND(source as *mut c_void)) };
        OPEN.fetch_sub(1, Ordering::AcqRel);
    });
    if !started {
        OPEN.fetch_sub(1, Ordering::AcqRel);
    }
    started
}

/// For the checks: the newest one's window.
#[no_mangle]
pub extern "C" fn otb_mini_window() -> *mut c_void {
    LAST.load(Ordering::Acquire) as *mut c_void
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn keeps_the_shape() {
        assert_eq!(fitted(SIZE { cx: 1920, cy: 1080 }, 380, 1.), (380, 214));
        assert_eq!(fitted(SIZE { cx: 1920, cy: 1080 }, 10, 1.), (120, 68));
        assert_eq!(fitted(SIZE { cx: 1000, cy: 4000 }, 1400, 1.), (350, 1400));
        assert_eq!(fitted(SIZE { cx: 4000, cy: 10 }, 400, 1.), (400, 40));
    }
}
