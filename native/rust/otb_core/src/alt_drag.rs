//! With Alt held a window is moved by dragging any part of it, and made larger or smaller with the right button from the
//! nearest corner. Off by default: some programs use Alt and the mouse themselves.

use crate::files::aside;
use crate::window_ops::{class_of, Window};
use std::sync::atomic::{AtomicU32, AtomicUsize, Ordering};
use std::sync::Mutex;
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, POINT, RECT, WPARAM};
use windows::Win32::Graphics::Gdi::{GetMonitorInfoW, MonitorFromWindow, MONITORINFO, MONITOR_DEFAULTTONEAREST};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::Input::KeyboardAndMouse::{GetAsyncKeyState, SendInput, INPUT, INPUT_0, INPUT_KEYBOARD, KEYBDINPUT, KEYEVENTF_KEYUP, VIRTUAL_KEY, VK_CONTROL, VK_LWIN, VK_MENU, VK_RWIN, VK_SHIFT};
use windows::Win32::UI::WindowsAndMessaging::*;

const LEAST: i32 = 160;

#[derive(Clone, Copy)]
struct Drag {
    window: isize,
    from: POINT,
    rect: RECT,
    /// None: it is moved; else whether the right and the lower side follow the pointer.
    sides: Option<(bool, bool)>,
}

static THREAD: AtomicU32 = AtomicU32::new(0);
static TURN: AtomicU32 = AtomicU32::new(0);
static MARK: AtomicUsize = AtomicUsize::new(0);
static DRAG: Mutex<Option<Drag>> = Mutex::new(None);

fn drag() -> std::sync::MutexGuard<'static, Option<Drag>> {
    DRAG.lock().unwrap_or_else(|broken| broken.into_inner())
}

impl Drag {
    fn at(&self, now: POINT) -> RECT {
        let (dx, dy) = (now.x - self.from.x, now.y - self.from.y);
        let mut rect = self.rect;
        match self.sides {
            None => {
                rect.left += dx;
                rect.right += dx;
                rect.top += dy;
                rect.bottom += dy;
            }
            Some((right, low)) => {
                if right { rect.right = (rect.right + dx).max(rect.left + LEAST) } else { rect.left = (rect.left + dx).min(rect.right - LEAST) }
                if low { rect.bottom = (rect.bottom + dy).max(rect.top + LEAST) } else { rect.top = (rect.top + dy).min(rect.bottom - LEAST) }
            }
        }
        rect
    }

    unsafe fn go(&self, now: POINT) {
        let to = self.at(now);
        let _ = SetWindowPos(HWND(self.window as *mut _), None, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
}

/// A normal window of another program that is neither maximized nor covers its screen.
unsafe fn movable(window: HWND, probing: bool) -> Option<RECT> {
    let mut process = 0;
    GetWindowThreadProcessId(window, Some(&mut process));
    let style = GetWindowLongPtrW(window, GWL_STYLE) as u32;
    if window.is_invalid() || (process == std::process::id() && !probing) || IsZoomed(window).as_bool() || style & (WS_CAPTION.0 | WS_THICKFRAME.0) == 0 {
        return None;
    }
    if ["Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd"].contains(&class_of(window).as_str()) {
        return None;
    }
    let (mut rect, mut info) = (RECT::default(), MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() });
    GetWindowRect(window, &mut rect).ok()?;
    let screen = GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mut info).as_bool().then_some(info.rcMonitor)?;
    (rect.left > screen.left || rect.top > screen.top || rect.right < screen.right || rect.bottom < screen.bottom).then_some(rect)
}

unsafe fn begin(window: HWND, at: POINT, size: bool, probing: bool) -> bool {
    let Some(rect) = movable(window, probing) else { return false };
    let resizable = GetWindowLongPtrW(window, GWL_STYLE) as u32 & WS_THICKFRAME.0 != 0;
    if size && !resizable {
        return false;
    }
    let sides = size.then_some((at.x >= (rect.left + rect.right) / 2, at.y >= (rect.top + rect.bottom) / 2));
    *drag() = Some(Drag { window: window.0 as isize, from: at, rect, sides });
    true
}

/// A key that means nothing, between Alt going down and up: Alt alone would open the window's menu.
unsafe fn blur_alt() {
    let key = |up: bool| INPUT {
        r#type: INPUT_KEYBOARD,
        Anonymous: INPUT_0 { ki: KEYBDINPUT { wVk: VIRTUAL_KEY(0xE8), dwFlags: if up { KEYEVENTF_KEYUP } else { Default::default() }, dwExtraInfo: MARK.load(Ordering::Acquire), ..Default::default() } },
    };
    SendInput(&[key(false), key(true)], size_of::<INPUT>() as i32);
}

unsafe extern "system" fn mouse(code: i32, w: WPARAM, l: LPARAM) -> LRESULT {
    let next = || CallNextHookEx(None, code, w, l);
    let Some(facts) = (l.0 as *const MSLLHOOKSTRUCT).as_ref().filter(|_| code >= 0) else { return next() };
    let going = *drag();
    match (w.0 as u32, going) {
        (WM_MOUSEMOVE, Some(drag)) => drag.go(facts.pt),
        (WM_LBUTTONUP | WM_RBUTTONUP, Some(was)) => {
            // The button that began it ends it; the program never saw the press.
            if was.sides.is_some() == (w.0 as u32 == WM_RBUTTONUP) {
                *drag() = None;
                return LRESULT(1);
            }
        }
        (WM_LBUTTONDOWN | WM_RBUTTONDOWN, None) => {
            let held = |key: VIRTUAL_KEY| GetAsyncKeyState(key.0.into()) < 0;
            if held(VK_MENU) && ![VK_CONTROL, VK_SHIFT, VK_LWIN, VK_RWIN].into_iter().any(held) {
                let window = GetAncestor(WindowFromPoint(facts.pt), GA_ROOT);
                if begin(window, facts.pt, w.0 as u32 == WM_RBUTTONDOWN, false) {
                    blur_alt();
                    return LRESULT(1);
                }
            }
        }
        _ => {}
    }
    next()
}

fn listen(turn: u32) {
    unsafe {
        let mut message = MSG::default();
        let _ = PeekMessageW(&mut message, None, WM_USER, WM_USER, PM_NOREMOVE);
        THREAD.store(GetCurrentThreadId(), Ordering::SeqCst);
        if TURN.load(Ordering::SeqCst) != turn {
            let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
            return;
        }
        let hook = GetModuleHandleW(None).ok().and_then(|module| SetWindowsHookExW(WH_MOUSE_LL, Some(mouse), Some(module.into()), 0).ok());
        while TURN.load(Ordering::SeqCst) == turn && GetMessageW(&mut message, None, 0, 0).0 > 0 {}
        if let Some(hook) = hook {
            let _ = UnhookWindowsHookEx(hook);
        }
        *drag() = None;
        let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
    }
}

/// `mark` is put on the key this sends, so that the app's own key hook leaves it alone.
#[no_mangle]
pub extern "C" fn otb_alt_drag_set(wanted: bool, mark: usize) {
    static ON: AtomicU32 = AtomicU32::new(0);
    MARK.store(mark, Ordering::Release);
    if ON.swap(wanted.into(), Ordering::AcqRel) == u32::from(wanted) {
        return;
    }
    let turn = TURN.fetch_add(1, Ordering::SeqCst) + 1;
    let thread = THREAD.load(Ordering::SeqCst);
    if thread != 0 {
        let _ = unsafe { PostThreadMessageW(thread, WM_QUIT, WPARAM(0), LPARAM(0)) };
    }
    if wanted {
        aside("Alt and drag", move || listen(turn));
    }
}

/// For the checks: a drag of the caller's own window without the mouse.
///
/// # Safety
/// `window` is a window.
#[no_mangle]
pub unsafe extern "C" fn otb_alt_drag_probe(window: Window, x: i32, y: i32, to_x: i32, to_y: i32, size: bool) -> bool {
    if !begin(HWND(window), POINT { x, y }, size, true) {
        return false;
    }
    let going = drag().take();
    going.map(|drag| drag.go(POINT { x: to_x, y: to_y })).is_some()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn moves_and_corners() {
        let rect = RECT { left: 100, top: 100, right: 500, bottom: 400 };
        let to = |sides, x, y| {
            let at = Drag { window: 0, from: POINT { x: 200, y: 200 }, rect, sides }.at(POINT { x, y });
            (at.left, at.top, at.right, at.bottom)
        };
        assert_eq!(to(None, 250, 190), (150, 90, 550, 390));
        assert_eq!(to(Some((true, true)), 250, 220), (100, 100, 550, 420));
        assert_eq!(to(Some((false, false)), 190, 210), (90, 110, 500, 400));
        // Never turned inside out.
        assert_eq!(to(Some((true, true)), -900, -900), (100, 100, 100 + LEAST, 100 + LEAST));
        assert_eq!(to(Some((false, false)), 2000, 2000), (500 - LEAST, 400 - LEAST, 500, 400));
    }
}
