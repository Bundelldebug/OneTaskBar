//! Whether another program's window lies over the taskbar: "hide only while covered". One thread hears of windows that
//! come, go, move and change size, and tells a dock only when the answer changes, so nobody asks again and again.

use crate::files::aside;
use crate::window_ops::class_of;
use core::ffi::c_void;
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::Mutex;
use windows::core::BOOL;
use windows::Win32::Foundation::{HWND, LPARAM, RECT, WPARAM};
use windows::Win32::Graphics::Dwm::{DwmGetWindowAttribute, DWMWA_CLOAKED, DWMWA_EXTENDED_FRAME_BOUNDS};
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::Accessibility::{SetWinEventHook, UnhookWinEvent, HWINEVENTHOOK};
use windows::Win32::UI::WindowsAndMessaging::*;

struct Dock {
    window: isize,
    message: u32,
    pieces: Vec<RECT>,
    /// What it was told last.
    told: Option<bool>,
}

static DOCKS: Mutex<Vec<Dock>> = Mutex::new(Vec::new());
static THREAD: AtomicU32 = AtomicU32::new(0);
const LOOK: u32 = WM_APP + 1;
/// Moving a window tells of every step; it is looked at ten times a second at most.
const PAUSE: u32 = 100;

thread_local! {
    static WAITING: std::cell::Cell<usize> = const { std::cell::Cell::new(0) };
    static MOVES: std::cell::Cell<HWINEVENTHOOK> = const { std::cell::Cell::new(HWINEVENTHOOK(core::ptr::null_mut())) };
}

fn over(a: &RECT, b: &RECT) -> bool {
    a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom
}

/// Windows' own bars, the desktop and what lets the pointer through do not cover anything.
fn counts(class: &str, style: u32) -> bool {
    style & (WS_EX_TRANSPARENT.0 | WS_EX_TOOLWINDOW.0) == 0
        && !matches!(class, "" | "Progman" | "WorkerW" | "Shell_TrayWnd" | "Shell_SecondaryTrayWnd" | "XamlExplorerHostIslandWindow" | "ForegroundStaging" | "TopLevelWindowForOverflowXamlIsland")
}

unsafe extern "system" fn gather(window: HWND, found: LPARAM) -> BOOL {
    let found = &mut *(found.0 as *mut Vec<RECT>);
    let mut process = 0;
    if IsWindowVisible(window).as_bool() && !IsIconic(window).as_bool() {
        GetWindowThreadProcessId(window, Some(&mut process));
        let mut cloaked = 0u32;
        let _ = DwmGetWindowAttribute(window, DWMWA_CLOAKED, &mut cloaked as *mut u32 as *mut c_void, 4);
        if process != std::process::id() && cloaked == 0 && counts(&class_of(window), GetWindowLongPtrW(window, GWL_EXSTYLE) as u32) {
            // What is seen of it: a window's own rectangle has an empty edge around it.
            let mut at = RECT::default();
            if DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &mut at as *mut RECT as *mut c_void, size_of::<RECT>() as u32).is_ok() || GetWindowRect(window, &mut at).is_ok() {
                found.push(at);
            }
        }
    }
    true.into()
}

fn look() {
    let mut windows: Vec<RECT> = Vec::new();
    unsafe { _ = EnumWindows(Some(gather), LPARAM(&mut windows as *mut _ as isize)) };
    for dock in DOCKS.lock().unwrap_or_else(|e| e.into_inner()).iter_mut() {
        let covered = dock.pieces.iter().any(|piece| windows.iter().any(|window| over(piece, window)));
        if dock.told != Some(covered) {
            dock.told = Some(covered);
            unsafe { _ = PostMessageW(Some(HWND(dock.window as *mut c_void)), dock.message, WPARAM(0), LPARAM(covered as isize)) };
        }
    }
}

unsafe extern "system" fn due(_: HWND, _: u32, timer: usize, _: u32) {
    let _ = KillTimer(None, timer);
    WAITING.set(0);
    look();
}

fn soon() {
    if WAITING.get() == 0 {
        WAITING.set(unsafe { SetTimer(None, 0, PAUSE, Some(due)) });
    }
}

/// Moves are heard of the window in use only: every other window's would come with each step of the pointer.
unsafe fn follow_front() {
    let old = MOVES.replace(HWINEVENTHOOK::default());
    if !old.is_invalid() {
        let _ = UnhookWinEvent(old);
    }
    let mut process = 0;
    let thread = GetWindowThreadProcessId(GetForegroundWindow(), Some(&mut process));
    if thread != 0 && process != std::process::id() {
        MOVES.set(SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, None, Some(heard), process, thread, WINEVENT_OUTOFCONTEXT));
    }
}

unsafe extern "system" fn heard(_: HWINEVENTHOOK, event: u32, window: HWND, object: i32, child: i32, _: u32, _: u32) {
    if object != 0 || child != 0 || window.is_invalid() {
        return;
    }
    if event == EVENT_SYSTEM_FOREGROUND {
        follow_front();
    } else if event >= EVENT_OBJECT_CREATE && GetWindowLongPtrW(window, GWL_STYLE) as u32 & WS_CHILD.0 != 0 {
        return;
    }
    soon();
}

fn live() {
    unsafe {
        let mut message = MSG::default();
        let hear = |from, to| SetWinEventHook(from, to, None, Some(heard), 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        let hooks = [
            hear(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND),
            hear(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND),
            hear(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND),
            hear(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE),
            hear(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED),
        ];
        follow_front();
        look();
        while GetMessageW(&mut message, None, 0, 0).0 > 0 {
            if message.message == LOOK && message.hwnd.is_invalid() {
                look();
            } else {
                DispatchMessageW(&message);
            }
        }
        for hook in hooks.into_iter().chain([MOVES.replace(HWINEVENTHOOK::default())]) {
            if !hook.is_invalid() {
                let _ = UnhookWinEvent(hook);
            }
        }
    }
}

/// Watches the `count` rectangles at `pieces` for the dock `window`, which gets `message` with 1 or 0 for its lParam when they become
/// covered or free (and once at the start). No rectangles: it is not watched any longer.
///
/// # Safety
/// `pieces` is `count` rectangles.
#[no_mangle]
pub unsafe extern "C" fn otb_cover_watch(window: *mut c_void, message: u32, pieces: *const RECT, count: usize) {
    let pieces = if pieces.is_null() { Vec::new() } else { core::slice::from_raw_parts(pieces, count).to_vec() };
    let mut docks = DOCKS.lock().unwrap_or_else(|e| e.into_inner());
    let at = docks.iter().position(|dock| dock.window == window as isize);
    match (at, pieces.is_empty()) {
        (Some(at), true) => _ = docks.remove(at),
        (Some(at), false) if docks[at].pieces == pieces => return,
        (Some(at), false) => docks[at].pieces = pieces,
        (None, true) => return,
        (None, false) => docks.push(Dock { window: window as isize, message, pieces, told: None }),
    }
    let empty = docks.is_empty();
    // Under the lock: the thread is there, or it is not, for whoever comes next.
    let thread = THREAD.load(Ordering::Acquire);
    if empty {
        if thread != 0 {
            THREAD.store(0, Ordering::Release);
            let _ = PostThreadMessageW(thread, WM_QUIT, WPARAM(0), LPARAM(0));
        }
    } else if thread != 0 {
        let _ = PostThreadMessageW(thread, LOOK, WPARAM(0), LPARAM(0));
    } else {
        let (ready, started) = std::sync::mpsc::channel::<()>();
        if aside("otb-cover", move || {
            // Its queue exists once it has a number; the lock is let go right after.
            unsafe { _ = PeekMessageW(&mut MSG::default(), None, 0, 0, PM_NOREMOVE) };
            THREAD.store(unsafe { GetCurrentThreadId() }, Ordering::Release);
            let _ = ready.send(());
            live();
        }) {
            let _ = started.recv();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn touching_is_not_covering() {
        let dock = RECT { left: 100, top: 900, right: 500, bottom: 944 };
        assert!(over(&dock, &RECT { left: 0, top: 0, right: 1000, bottom: 1000 }));
        assert!(over(&dock, &RECT { left: 450, top: 940, right: 800, bottom: 990 }));
        assert!(!over(&dock, &RECT { left: 0, top: 0, right: 1000, bottom: 900 }));
        assert!(!over(&dock, &RECT { left: 500, top: 0, right: 1000, bottom: 1000 }));
    }

    #[test]
    fn windows_own_bars_do_not_count() {
        assert!(counts("Chrome_WidgetWin_1", 0));
        assert!(!counts("Shell_TrayWnd", 0) && !counts("Progman", 0) && !counts("", 0));
        assert!(!counts("Overlay", WS_EX_TRANSPARENT.0) && !counts("Tip", WS_EX_TOOLWINDOW.0));
    }
}
