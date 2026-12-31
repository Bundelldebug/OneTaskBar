//! What the dock, the previews and the search do with other apps' windows.

use crate::ffi::slice;
use core::ffi::c_void;
use windows::core::{w, Owned, BOOL, PCWSTR};
use windows::Win32::Foundation::{COLORREF, ERROR_ACCESS_DENIED, HANDLE, HWND, LPARAM, RECT};
use windows::Win32::Graphics::Dwm::{DwmGetWindowAttribute, DWMWA_EXTENDED_FRAME_BOUNDS};
use windows::Win32::Graphics::Gdi::{EnumDisplayMonitors, GetMonitorInfoW, MonitorFromWindow, HDC, HMONITOR, MONITORINFO, MONITOR_DEFAULTTONEAREST};
use windows::Win32::System::Registry::{RegGetValueW, HKEY_CURRENT_USER, RRF_RT_REG_DWORD};
use windows::Win32::System::Threading::{GetCurrentProcessId, OpenProcess, TerminateProcess, PROCESS_TERMINATE};
use windows::Win32::UI::Input::KeyboardAndMouse::{
    SendInput, INPUT, INPUT_0, INPUT_KEYBOARD, INPUT_MOUSE, KEYBDINPUT, KEYEVENTF_EXTENDEDKEY, KEYEVENTF_KEYUP, MOUSEEVENTF_MOVE, MOUSEINPUT, VIRTUAL_KEY, VK_CONTROL, VK_LEFT,
    VK_LWIN, VK_RIGHT,
};
use windows::Win32::UI::Shell::ShellExecuteW;
use windows::Win32::UI::WindowsAndMessaging::{
    FindWindowExW, GetClassNameW, GetForegroundWindow, GetLayeredWindowAttributes, GetPropW, GetTopWindow, GetWindow, GetWindowLongPtrW, GetWindowRect, GetWindowThreadProcessId, IsIconic, IsWindow, IsWindowVisible,
    IsZoomed, RemovePropW, SetLayeredWindowAttributes, SetPropW, SetWindowLongPtrW, SetWindowPos, ShowWindow, GWL_EXSTYLE, GW_HWNDNEXT, HWND_NOTOPMOST, HWND_TOPMOST, LAYERED_WINDOW_ATTRIBUTES_FLAGS, LWA_ALPHA, SWP_ASYNCWINDOWPOS, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOOWNERZORDER, SWP_NOSIZE,
    SWP_NOZORDER, SW_HIDE, SW_MAXIMIZE, SW_RESTORE, WS_EX_LAYERED, WS_EX_TOPMOST,
};

pub type Window = *mut c_void;

pub fn class_of(window: HWND) -> String {
    let mut name = [0u16; 64];
    let length = unsafe { GetClassNameW(window, &mut name) }.max(0) as usize;
    String::from_utf16_lossy(&name[..length])
}

// ---- one window after another ----

/// In a fixed order: the order on the screen changes with every switch, and would only swap the first two. Null when
/// `front` is not one of them.
fn next_window(windows: &[Window], front: Window, step: i32) -> Window {
    let mut order = windows.to_vec();
    order.sort();
    let Some(at) = order.iter().position(|window| *window == front) else { return core::ptr::null_mut() };
    order[(at as i32 + step).rem_euclid(order.len() as i32) as usize]
}

/// The one of these windows that was used last; one on the taskbar only counts when all are.
fn last_used(windows: &[Window]) -> Window {
    let mut minimized: Window = core::ptr::null_mut();
    unsafe {
        let mut next = GetTopWindow(None).ok();
        while let Some(at) = next {
            if windows.contains(&at.0) && IsWindowVisible(at).as_bool() {
                if !IsIconic(at).as_bool() {
                    return at.0;
                }
                if minimized.is_null() {
                    minimized = at.0;
                }
            }
            next = GetWindow(at, GW_HWNDNEXT).ok();
        }
    }
    minimized
}

/// # Safety
/// `windows` holds `count` handles.
#[no_mangle]
pub unsafe extern "C" fn otb_window_next(windows: *const Window, count: usize, front: Window, step: i32) -> Window {
    next_window(slice(windows, count), front, step)
}

/// # Safety
/// `windows` holds `count` handles.
#[no_mangle]
pub unsafe extern "C" fn otb_window_last(windows: *const Window, count: usize) -> Window {
    last_used(slice(windows, count))
}

/// The window an app's next one is counted from: of an app that is in front the one seen on top, since a window raised
/// without becoming active counts too.
///
/// # Safety
/// `windows` holds `count` handles.
#[no_mangle]
pub unsafe extern "C" fn otb_window_on_top(windows: *const Window, count: usize) -> Window {
    let (windows, front) = (slice(windows, count), GetForegroundWindow().0);
    if !windows.contains(&front) {
        return front;
    }
    let top = last_used(windows);
    if top.is_null() { front } else { top }
}

/// Whole notches out of a wheel's or touchpad's small steps; `rest` keeps what is left. Turning back starts afresh.
///
/// # Safety
/// `rest` is a valid place.
#[no_mangle]
pub unsafe extern "C" fn otb_wheel_notches(rest: *mut i32, delta: i32) -> i32 {
    let Some(rest) = rest.as_mut() else { return 0 };
    if (*rest > 0) != (delta > 0) {
        *rest = 0;
    }
    *rest += delta;
    let whole = *rest / 120;
    *rest -= whole * 120;
    whole
}

/// Windows lets the process with the last input bring a window to the front. A wheel notch, a drag or a key taken by the
/// hook does not count as this app's input; an empty mouse move, which moves nothing, does.
#[no_mangle]
pub extern "C" fn otb_may_activate() {
    let nothing = INPUT { r#type: INPUT_MOUSE, Anonymous: INPUT_0 { mi: MOUSEINPUT { dwFlags: MOUSEEVENTF_MOVE, ..Default::default() } } };
    unsafe { SendInput(&[nothing], size_of::<INPUT>() as i32) };
}

/// The next or the previous virtual desktop: Windows' own Ctrl+Win+arrow, which stops at the first and the last one.
/// `mark` tells this app's own keyboard hook to leave the keys alone.
#[no_mangle]
pub extern "C" fn otb_step_desktop(step: i32, mark: usize) {
    let arrow = if step > 0 { VK_RIGHT } else { VK_LEFT };
    let key = |code: VIRTUAL_KEY, up: bool| {
        let mut flags = Default::default();
        if code != VK_CONTROL {
            flags |= KEYEVENTF_EXTENDEDKEY;
        }
        if up {
            flags |= KEYEVENTF_KEYUP;
        }
        INPUT { r#type: INPUT_KEYBOARD, Anonymous: INPUT_0 { ki: KEYBDINPUT { wVk: code, dwFlags: flags, dwExtraInfo: mark, ..Default::default() } } }
    };
    let keys = [key(VK_CONTROL, false), key(VK_LWIN, false), key(arrow, false), key(arrow, true), key(VK_LWIN, true), key(VK_CONTROL, true)];
    unsafe { SendInput(&keys, size_of::<INPUT>() as i32) };
}

// ---- places ----

/// The part of `work` that window `index` of `count` takes side by side: halves, a half and two quarters, or quarters.
fn part(work: RECT, count: i32, index: i32) -> RECT {
    let (x, y) = ((work.left + work.right) / 2, (work.top + work.bottom) / 2);
    let (right, low, half) = match (count, index) {
        (..=1, _) => return work,
        (2, _) => (index != 0, false, true),
        (3, 0) => (false, false, true),
        (3, _) => (true, index == 2, false),
        _ => (index % 2 != 0, index / 2 != 0, false),
    };
    RECT {
        left: if right { x } else { work.left },
        right: if right { work.right } else { x },
        top: if low { y } else { work.top },
        bottom: if low || half { work.bottom } else { y },
    }
}

/// The same place and share of another screen, never larger than it.
fn on_screen(window: RECT, from: RECT, to: RECT) -> RECT {
    let along = |a: i32, b: i32, from_a: i32, from_b: i32, to_a: i32, to_b: i32| {
        let length = (b - a).min(to_b - to_a);
        let scale = f64::from(to_b - to_a) / f64::from((from_b - from_a).max(1));
        let start = (to_a + (f64::from(a - from_a) * scale) as i32).clamp(to_a, to_b - length);
        (start, start + length)
    };
    let (left, right) = along(window.left, window.right, from.left, from.right, to.left, to.right);
    let (top, bottom) = along(window.top, window.bottom, from.top, from.bottom, to.top, to.bottom);
    RECT { left, top, right, bottom }
}

fn rect_of(window: HWND) -> Option<RECT> {
    let mut rect = RECT::default();
    unsafe { GetWindowRect(window, &mut rect) }.is_ok().then_some(rect)
}

/// Puts a window there, its shadow outside. False when Windows refuses, as for an administrator's window.
pub fn place(window: HWND, to: RECT) -> bool {
    unsafe {
        if !IsWindow(Some(window)).as_bool() {
            return false;
        }
        if IsZoomed(window).as_bool() || IsIconic(window).as_bool() {
            let _ = ShowWindow(window, SW_RESTORE);
        }
        // The window's own rectangle takes in the shadow; what is seen is the frame inside it.
        let (mut frame, mut to) = (RECT::default(), to);
        let read = DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &mut frame as *mut _ as *mut _, size_of::<RECT>() as u32).is_ok();
        if let Some(outer) = rect_of(window).filter(|_| read && frame.right > frame.left) {
            to.left -= frame.left - outer.left;
            to.top -= frame.top - outer.top;
            to.right += outer.right - frame.right;
            to.bottom += outer.bottom - frame.bottom;
        }
        SetWindowPos(window, None, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_NOZORDER | SWP_NOACTIVATE).is_ok()
    }
}

pub fn work_area(monitor: HMONITOR) -> Option<RECT> {
    let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    unsafe { GetMonitorInfoW(monitor, &mut info) }.as_bool().then_some(info.rcWork)
}

/// Puts `window` in part `index` of `count` of the monitor that `beside` is on.
#[no_mangle]
pub extern "C" fn otb_window_tile(window: Window, beside: Window, count: i32, index: i32) -> bool {
    let monitor = unsafe { MonitorFromWindow(HWND(beside), MONITOR_DEFAULTTONEAREST) };
    work_area(monitor).is_some_and(|work| place(HWND(window), part(work, count, index)))
}

unsafe extern "system" fn each_screen(monitor: HMONITOR, _: HDC, _: *mut RECT, into: LPARAM) -> BOOL {
    (*(into.0 as *mut Vec<HMONITOR>)).push(monitor);
    true.into()
}

/// To the next monitor, with the same share of it; a maximized window is maximized there.
#[no_mangle]
pub extern "C" fn otb_window_next_monitor(window: Window) -> bool {
    let window = HWND(window);
    let mut screens: Vec<HMONITOR> = Vec::new();
    unsafe {
        let _ = EnumDisplayMonitors(None, None, Some(each_screen), LPARAM(&mut screens as *mut _ as isize));
        if !IsWindow(Some(window)).as_bool() || screens.len() < 2 {
            return false;
        }
        let here = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        let next = screens.iter().position(|screen| *screen == here).map_or(screens[0], |at| screens[(at + 1) % screens.len()]);
        let (Some(from), Some(to)) = (work_area(here), work_area(next)) else { return false };
        let maximized = IsZoomed(window).as_bool();
        if maximized || IsIconic(window).as_bool() {
            let _ = ShowWindow(window, SW_RESTORE);
        }
        let Some(rect) = rect_of(window) else { return false };
        let placed = on_screen(rect, from, to);
        let moved = SetWindowPos(window, None, placed.left, placed.top, placed.right - placed.left, placed.bottom - placed.top, SWP_NOZORDER | SWP_NOACTIVATE).is_ok();
        if maximized {
            let _ = ShowWindow(window, SW_MAXIMIZE);
        }
        moved
    }
}

#[no_mangle]
pub extern "C" fn otb_window_topmost(window: Window) -> bool {
    unsafe { GetWindowLongPtrW(HWND(window), GWL_EXSTYLE) as u32 & WS_EX_TOPMOST.0 != 0 }
}

/// Keeps a window above the others, or no longer. `below` (the dock) stays reachable over it; null for none.
#[no_mangle]
pub extern "C" fn otb_window_set_topmost(window: Window, on: bool, below: Window) -> bool {
    let after = match (on, below.is_null()) {
        (false, _) => HWND_NOTOPMOST,
        (true, true) => HWND_TOPMOST,
        (true, false) => HWND(below),
    };
    unsafe { SetWindowPos(HWND(window), Some(after), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS) }.is_ok()
}

// ---- seeing through ----

/// Set on a window that was made layered here, so that it is made plain again.
const SEEN_THROUGH: PCWSTR = w!("OneTaskBar.SeenThrough");

/// How much of a window is seen, in hundredths; 100 for one nobody made paler.
#[no_mangle]
pub extern "C" fn otb_window_opacity(window: Window) -> i32 {
    let (mut alpha, mut flags) = (255u8, LAYERED_WINDOW_ATTRIBUTES_FLAGS(0));
    let read = unsafe { GetLayeredWindowAttributes(HWND(window), None, Some(&mut alpha), Some(&mut flags)) }.is_ok();
    if read && flags.contains(LWA_ALPHA) { (i32::from(alpha) * 100 + 127) / 255 } else { 100 }
}

/// Lets what lies behind a window show through it. False for a window that draws its own transparency and where Windows
/// refuses, as for an administrator's window.
#[no_mangle]
pub extern "C" fn otb_window_set_opacity(window: Window, hundredths: i32) -> bool {
    let window = HWND(window);
    let hundredths = hundredths.clamp(20, 100);
    unsafe {
        let style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        let layered = style as u32 & WS_EX_LAYERED.0 != 0;
        let ours = !GetPropW(window, SEEN_THROUGH).is_invalid();
        if layered && !ours && GetLayeredWindowAttributes(window, None, None, None).is_err() {
            return false;
        }
        if hundredths == 100 && ours {
            let _ = RemovePropW(window, SEEN_THROUGH);
            SetWindowLongPtrW(window, GWL_EXSTYLE, style & !(WS_EX_LAYERED.0 as isize));
            return GetWindowLongPtrW(window, GWL_EXSTYLE) as u32 & WS_EX_LAYERED.0 == 0;
        }
        if !layered {
            if hundredths == 100 {
                return true;
            }
            SetWindowLongPtrW(window, GWL_EXSTYLE, style | WS_EX_LAYERED.0 as isize);
            if GetWindowLongPtrW(window, GWL_EXSTYLE) as u32 & WS_EX_LAYERED.0 == 0 {
                return false;
            }
            let _ = SetPropW(window, SEEN_THROUGH, Some(HANDLE(1 as *mut c_void)));
        }
        SetLayeredWindowAttributes(window, COLORREF(0), ((hundredths * 255 + 50) / 100) as u8, LWA_ALPHA).is_ok()
    }
}

// ---- ending an app ----

/// The process behind a window: a packaged app's own, not the frame it is shown in. 0 when it is not known.
pub fn app_process(window: HWND) -> u32 {
    let mut process = 0;
    unsafe {
        let shown = if class_of(window) == "ApplicationFrameWindow" {
            FindWindowExW(Some(window), None, w!("Windows.UI.Core.CoreWindow"), PCWSTR::null()).unwrap_or_default()
        } else {
            window
        };
        if !shown.is_invalid() {
            GetWindowThreadProcessId(shown, Some(&mut process));
        }
    }
    process
}

/// Ends the programs behind these windows without asking them; answers how many. For an administrator's program Windows
/// asks first.
///
/// # Safety
/// `windows` holds `count` handles.
#[no_mangle]
pub unsafe extern "C" fn otb_end_task(windows: *const Window, count: usize) -> i32 {
    let mut processes: Vec<u32> = slice(windows, count).iter().map(|window| HWND(*window)).filter(|window| IsWindow(Some(*window)).as_bool()).map(app_process).collect();
    processes.sort_unstable();
    processes.dedup();
    let mut ended = 0;
    for process in processes.into_iter().filter(|id| *id != 0 && *id != GetCurrentProcessId()) {
        let done = OpenProcess(PROCESS_TERMINATE, false, process).and_then(|handle| {
            let handle: Owned<HANDLE> = Owned::new(handle);
            TerminateProcess(*handle, 1)
        });
        match done {
            Ok(()) => ended += 1,
            Err(error) if error.code() == ERROR_ACCESS_DENIED.to_hresult() => {
                let what = crate::ffi::wide(&format!("/F /PID {process}"));
                ShellExecuteW(None, w!("runas"), w!("taskkill.exe"), PCWSTR(what.as_ptr()), PCWSTR::null(), SW_HIDE);
            }
            Err(_) => {}
        }
    }
    ended
}

/// Where Windows keeps its own "End task" switch (Settings, System, Advanced).
const TASKBAR_DEVELOPER: PCWSTR = w!("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings");

fn end_task_switch(key: PCWSTR) -> bool {
    let (mut on, mut size) = (0u32, size_of::<u32>() as u32);
    let read = unsafe { RegGetValueW(HKEY_CURRENT_USER, key, w!("TaskbarEndTask"), RRF_RT_REG_DWORD, None, Some(&mut on as *mut u32 as *mut c_void), Some(&mut size)) };
    read.is_ok() && on == 1
}

/// True when Windows is set to offer "End task" on its taskbar. Off, as in Windows, until it was ever switched.
#[no_mangle]
pub extern "C" fn otb_taskbar_end_task() -> bool {
    end_task_switch(TASKBAR_DEVELOPER)
}

/// A small window whose screen was taken away comes back onto the nearest one.
pub unsafe fn back_on_screen(window: HWND) {
    use windows::Win32::Graphics::Gdi::{GetMonitorInfoW, MonitorFromWindow, MONITORINFO, MONITOR_DEFAULTTONEAREST, MONITOR_DEFAULTTONULL};
    use windows::Win32::UI::WindowsAndMessaging::{GetWindowRect, SetWindowPos, SWP_NOACTIVATE, SWP_NOSIZE, SWP_NOZORDER};
    if !MonitorFromWindow(window, MONITOR_DEFAULTTONULL).is_invalid() {
        return;
    }
    let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    let mut at = windows::Win32::Foundation::RECT::default();
    if GetWindowRect(window, &mut at).is_ok() && GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mut info).as_bool() {
        let work = info.rcWork;
        let near = |wish: i32, size: i32, low: i32, high: i32| wish.min(high - size - 12).max(low + 12);
        let _ = SetWindowPos(window, None, near(at.left, at.right - at.left, work.left, work.right), near(at.top, at.bottom - at.top, work.top, work.bottom), 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOZORDER);
    }
}

/// What other programs sent to this thread's windows is answered, for a window that draws by itself in a loop.
pub fn answer() {
    use windows::Win32::UI::WindowsAndMessaging::{DispatchMessageW, PeekMessageW, MSG, PM_REMOVE};
    let mut message = MSG::default();
    unsafe {
        while PeekMessageW(&mut message, None, 0, 0, PM_REMOVE).as_bool() {
            DispatchMessageW(&message);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn rect(left: i32, top: i32, right: i32, bottom: i32) -> RECT {
        RECT { left, top, right, bottom }
    }

    #[test]
    fn cycling_reaches_every_window() {
        let window = |n: usize| n as Window;
        // The front window is first each time, as Windows lists them.
        let a = next_window(&[window(10), window(20), window(30)], window(10), 1);
        let b = next_window(&[a, window(10), window(30)], a, 1);
        let c = next_window(&[b, a, window(10)], b, 1);
        assert_eq!((a, b, c), (window(20), window(30), window(10)));
        assert_eq!(next_window(&[window(10), window(20), window(30)], window(10), -1), window(30));
        assert!(next_window(&[window(10)], window(99), 1).is_null() && next_window(&[], window(1), 1).is_null());
    }

    #[test]
    fn the_end_task_switch_is_read() {
        use windows::Win32::System::Registry::{RegDeleteTreeW, RegSetKeyValueW, REG_DWORD};
        let name = crate::ffi::wide(&format!("Software\\OneTaskBar-test-{}", std::process::id()));
        let key = PCWSTR(name.as_ptr());
        let set = |value: u32| unsafe { RegSetKeyValueW(HKEY_CURRENT_USER, key, w!("TaskbarEndTask"), REG_DWORD.0, Some(&value as *const u32 as *const c_void), 4) }.is_ok();
        let missing = end_task_switch(key);
        let on = set(1) && end_task_switch(key);
        let off = set(0) && !end_task_switch(key);
        let _ = unsafe { RegDeleteTreeW(HKEY_CURRENT_USER, key) };
        assert_eq!((missing, on, off), (false, true, true));
    }

    #[test]
    fn small_steps_make_a_notch() {
        let mut rest = 0;
        let whole: i32 = (0..5).map(|_| unsafe { otb_wheel_notches(&mut rest, 30) }).sum();
        assert_eq!((whole, rest), (1, 30));
        assert_eq!(unsafe { (otb_wheel_notches(&mut rest, -90), otb_wheel_notches(&mut rest, -40)) }, (0, -1));
    }

    #[test]
    fn parts_cover_the_screen() {
        let work = rect(0, 0, 1921, 1040);
        for count in 1..=4 {
            let area: i64 = (0..count).map(|i| part(work, count, i)).map(|r| i64::from(r.right - r.left) * i64::from(r.bottom - r.top)).sum();
            assert_eq!(area, 1921 * 1040, "{count}");
        }
        assert_eq!(part(work, 2, 1), rect(960, 0, 1921, 1040));
        assert_eq!(part(work, 3, 2), rect(960, 520, 1921, 1040));
        assert_eq!(part(work, 4, 3), rect(960, 520, 1921, 1040));
    }

    #[test]
    fn a_window_keeps_its_share() {
        let placed = on_screen(rect(960, 0, 1920, 1040), rect(0, 0, 1920, 1040), rect(1920, 0, 3200, 984));
        assert_eq!((placed.left, placed.top, placed.bottom), (2240, 0, 984));
        assert!(placed.right <= 3200);
    }
}
