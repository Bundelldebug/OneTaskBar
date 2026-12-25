//! The open windows of a screen side by side in a grid, and back to where they were.

use crate::ffi::{say, slice};
use crate::files::aside;
use crate::layouts::open_handles;
use crate::pick::tell;
use crate::window_ops::{place, work_area, Window};
use std::sync::Mutex;
use windows::Win32::Foundation::{HWND, POINT, RECT};
use windows::Win32::Graphics::Gdi::{MonitorFromPoint, MonitorFromWindow, HMONITOR, MONITOR_DEFAULTTONEAREST};
use windows::Win32::UI::WindowsAndMessaging::{GetCursorPos, GetWindowLongPtrW, GetWindowPlacement, IsIconic, IsWindow, SetWindowPlacement, GWL_STYLE, WINDOWPLACEMENT, WPF_ASYNCWINDOWPLACEMENT, WS_THICKFRAME};

/// More would be too small to use.
const MOST: usize = 12;

/// Window and where it was.
static BEFORE: Mutex<Vec<(isize, WINDOWPLACEMENT)>> = Mutex::new(Vec::new());

fn before() -> std::sync::MutexGuard<'static, Vec<(isize, WINDOWPLACEMENT)>> {
    BEFORE.lock().unwrap_or_else(|broken| broken.into_inner())
}

/// How many windows each row takes, the fuller rows last; wide screens get columns first.
fn rows(count: usize, wide: bool) -> Vec<usize> {
    if count == 0 {
        return Vec::new();
    }
    let side = (count as f32).sqrt();
    let rows = if wide { count.div_ceil(side.ceil() as usize) } else { side.ceil() as usize };
    (0..rows).map(|row| count / rows + usize::from(row >= rows - count % rows)).collect()
}

fn cells(work: RECT, count: usize) -> Vec<RECT> {
    let (width, height) = (work.right - work.left, work.bottom - work.top);
    let rows = rows(count, width >= height);
    let part = |length: i32, index: usize, of: usize| (i64::from(length) * index as i64 / of as i64) as i32;
    let mut found = Vec::new();
    for (row, columns) in rows.iter().enumerate() {
        for column in 0..*columns {
            found.push(RECT {
                left: work.left + part(width, column, *columns),
                right: work.left + part(width, column + 1, *columns),
                top: work.top + part(height, row, rows.len()),
                bottom: work.top + part(height, row + 1, rows.len()),
            });
        }
    }
    found
}

unsafe fn arrange(windows: Vec<HWND>, screen: HMONITOR) -> usize {
    let Some(work) = work_area(screen) else { return 0 };
    let mut own: Vec<(HWND, WINDOWPLACEMENT)> = windows
        .into_iter()
        // What cannot be made smaller stays as it is.
        .filter(|window| !IsIconic(*window).as_bool() && MonitorFromWindow(*window, MONITOR_DEFAULTTONEAREST) == screen && GetWindowLongPtrW(*window, GWL_STYLE) as u32 & WS_THICKFRAME.0 != 0)
        .filter_map(|window| {
            let mut at = WINDOWPLACEMENT { length: size_of::<WINDOWPLACEMENT>() as u32, ..Default::default() };
            GetWindowPlacement(window, &mut at).is_ok().then_some((window, at))
        })
        .collect();
    own.truncate(MOST);
    if own.len() < 2 {
        return 0;
    }
    let mut kept = Vec::new();
    for ((window, at), cell) in own.iter().zip(cells(work, own.len())) {
        if place(*window, cell) {
            kept.push((window.0 as isize, *at));
        }
    }
    let count = kept.len();
    if count != 0 {
        *before() = kept;
    }
    count
}

unsafe fn back() -> usize {
    core::mem::take(&mut *before())
        .into_iter()
        .filter(|(window, at)| {
            let window = HWND(*window as *mut _);
            let mut at = *at;
            at.flags |= WPF_ASYNCWINDOWPLACEMENT;
            IsWindow(Some(window)).as_bool() && SetWindowPlacement(window, &at).is_ok()
        })
        .count()
}

/// The windows of the screen with the pointer in a grid; `undo`: back to where they were.
#[no_mangle]
pub extern "C" fn otb_grid(undo: bool, lang: i32) {
    let mut near = POINT::default();
    let _ = unsafe { GetCursorPos(&mut near) };
    aside("window grid", move || {
        let count = unsafe { if undo { back() } else { arrange(open_handles(), MonitorFromPoint(near, MONITOR_DEFAULTTONEAREST)) } };
        let words = match (count, undo) {
            (0, true) => say(lang, ["되돌릴 창이 없습니다", "No windows to put back", "元に戻すウィンドウがありません", "没有可还原的窗口"]),
            (0, false) => say(lang, ["이 화면에 나란히 놓을 창이 둘 이상 없습니다", "This screen has fewer than two windows to arrange", "この画面には並べるウィンドウが 2 つ以上ありません", "此屏幕上可排列的窗口不足两个"]),
            (_, true) => say(lang, ["창 {}개를 원래 자리로 되돌렸습니다", "Put {} windows back", "ウィンドウ {} 個を元に戻しました", "已还原 {} 个窗口"]),
            (_, false) => say(lang, ["창 {}개를 나란히 놓았습니다", "Arranged {} windows", "ウィンドウ {} 個を並べました", "已排列 {} 个窗口"]),
        };
        tell(&words.replace("{}", &count.to_string()), None, near, 1800);
    });
}

/// Whether the last grid can be undone.
#[no_mangle]
pub extern "C" fn otb_grid_kept() -> bool {
    before().iter().any(|(window, _)| unsafe { IsWindow(Some(HWND(*window as *mut _))) }.as_bool())
}

/// For the checks: only these windows of the caller's own.
///
/// # Safety
/// `windows` holds `count` handles.
#[no_mangle]
pub unsafe extern "C" fn otb_grid_probe(windows: *const Window, count: usize, undo: bool) -> i32 {
    let own: Vec<HWND> = slice(windows, count).iter().map(|window| HWND(*window)).collect();
    let Some(first) = own.first() else { return 0 };
    let screen = MonitorFromWindow(*first, MONITOR_DEFAULTTONEAREST);
    (if undo { back() } else { arrange(own, screen) }) as i32
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn whole_screen_used() {
        assert_eq!((rows(2, true), rows(3, true), rows(5, true), rows(7, true)), (vec![2], vec![1, 2], vec![2, 3], vec![2, 2, 3]));
        assert_eq!(rows(2, false), vec![1, 1]);
        for (count, work) in (1..=MOST).flat_map(|count| [(count, RECT { left: 0, top: 0, right: 2560, bottom: 1372 }), (count, RECT { left: -1080, top: 40, right: 0, bottom: 1900 })]) {
            let all = cells(work, count);
            let area: i64 = all.iter().map(|cell| i64::from(cell.right - cell.left) * i64::from(cell.bottom - cell.top)).sum();
            assert_eq!((all.len(), area), (count, i64::from(work.right - work.left) * i64::from(work.bottom - work.top)));
        }
    }
}
