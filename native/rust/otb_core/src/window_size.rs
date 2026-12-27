//! "창 크기": a window at a usual size, for a recording or a look at a page, about where it stands; or in the middle.

use crate::ffi::{say, OtbText};
use crate::window_ops::{place, work_area, Window};
use windows::Win32::Foundation::{HWND, RECT};
use windows::Win32::Graphics::Dwm::{DwmGetWindowAttribute, DWMWA_EXTENDED_FRAME_BOUNDS};
use windows::Win32::Graphics::Gdi::{MonitorFromWindow, MONITOR_DEFAULTTONEAREST};
use windows::Win32::UI::WindowsAndMessaging::{GetWindowLongPtrW, IsIconic, IsZoomed, ShowWindow, GWL_STYLE, SW_RESTORE, WS_THICKFRAME};

const SIZES: [(i32, i32); 6] = [(1024, 768), (1280, 720), (1280, 800), (1600, 900), (1920, 1080), (2560, 1440)];

/// This size about the middle of `now`, wholly inside `work`. None when it is larger than that.
fn sized(now: RECT, work: RECT, (wide, high): (i32, i32)) -> Option<RECT> {
    if wide > work.right - work.left || high > work.bottom - work.top {
        return None;
    }
    let left = ((now.left + now.right - wide) / 2).clamp(work.left, work.right - wide);
    let top = ((now.top + now.bottom - high) / 2).clamp(work.top, work.bottom - high);
    Some(RECT { left, top, right: left + wide, bottom: top + high })
}

fn seen(window: HWND) -> Option<RECT> {
    let mut frame = RECT::default();
    unsafe { DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &mut frame as *mut _ as *mut _, size_of::<RECT>() as u32) }.ok()?;
    Some(frame)
}

/// Entry `index` of the menu, empty when it is not for this window; a text for each index below 7.
#[no_mangle]
pub extern "C" fn otb_window_size_name(window: Window, index: i32, lang: i32) -> OtbText {
    let window = HWND(window);
    if index == 0 {
        return say(lang, ["화면 가운데로", "To the middle of the screen", "画面の中央へ", "移到屏幕中央"]).into();
    }
    let Some(size) = SIZES.get(index as usize - 1) else { return OtbText::EMPTY };
    let sizable = unsafe { GetWindowLongPtrW(window, GWL_STYLE) } as u32 & WS_THICKFRAME.0 != 0;
    let fits = work_area(unsafe { MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) }).is_some_and(|work| sized(work, work, *size).is_some());
    if sizable && fits { format!("{} × {}", size.0, size.1).into() } else { OtbText::EMPTY }
}

/// In pixels of the screen, as a recording counts them. False when Windows or the window refuses.
#[no_mangle]
pub extern "C" fn otb_window_size(window: Window, index: i32) -> bool {
    let window = HWND(window);
    unsafe {
        if IsZoomed(window).as_bool() || IsIconic(window).as_bool() {
            _ = ShowWindow(window, SW_RESTORE);
        }
    }
    let (Some(now), Some(work)) = (seen(window), work_area(unsafe { MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) })) else { return false };
    let to = if index == 0 {
        let size = ((now.right - now.left).min(work.right - work.left), (now.bottom - now.top).min(work.bottom - work.top));
        sized(work, work, size)
    } else {
        SIZES.get(index as usize - 1).and_then(|size| sized(now, work, *size))
    };
    to.is_some_and(|to| place(window, to))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stays_inside() {
        let work = RECT { left: 0, top: 0, right: 1920, bottom: 1032 };
        let near = RECT { left: 1700, top: 900, right: 1900, bottom: 1000 };
        assert_eq!(sized(near, work, (1280, 720)), Some(RECT { left: 640, top: 312, right: 1920, bottom: 1032 }));
        let middle = RECT { left: 800, top: 400, right: 1000, bottom: 600 };
        assert_eq!(sized(middle, work, (400, 200)), Some(RECT { left: 700, top: 400, right: 1100, bottom: 600 }));
        assert_eq!(sized(middle, work, (1920, 1080)), None);
    }
}
