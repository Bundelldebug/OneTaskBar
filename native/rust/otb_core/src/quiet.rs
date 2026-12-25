//! Do-not-disturb for a time. When it ends is kept in a file, so that it ends also when the app was started again in
//! between; the C++ side switches Windows' own setting.

use crate::awake::words;
use crate::ffi::{string, OtbText};
use crate::files::aside;
use core::ffi::c_void;
use std::path::PathBuf;
use std::sync::{Condvar, Mutex};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
use windows::Win32::UI::WindowsAndMessaging::PostMessageW;

struct State {
    turn: u32,
    end: u64, // seconds since 1970, 0 for none
    file: PathBuf,
    window: isize,
    message: u32,
}

static STATE: Mutex<State> = Mutex::new(State { turn: 0, end: 0, file: PathBuf::new(), window: 0, message: 0 });
static CHANGED: Condvar = Condvar::new();

fn state() -> std::sync::MutexGuard<'static, State> {
    STATE.lock().unwrap_or_else(|broken| broken.into_inner())
}

fn now() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |time| time.as_secs())
}

impl State {
    fn keep(&self) {
        if self.file.as_os_str().is_empty() {
            return;
        }
        let _ = if self.end == 0 { std::fs::remove_file(&self.file) } else { std::fs::write(&self.file, self.end.to_string()) };
    }
}

fn wait(turn: u32) {
    let mut kept = state();
    loop {
        if kept.turn != turn || kept.end == 0 {
            return;
        }
        let left = kept.end.saturating_sub(now());
        if left == 0 {
            break;
        }
        // Not in one piece: the clock goes on while the PC sleeps.
        kept = CHANGED.wait_timeout(kept, Duration::from_secs(left.min(30))).unwrap_or_else(|broken| broken.into_inner()).0;
    }
    kept.end = 0;
    kept.keep();
    let _ = unsafe { PostMessageW(Some(HWND(kept.window as *mut c_void)), kept.message, WPARAM(0), LPARAM(0)) };
}

fn begin(mut kept: std::sync::MutexGuard<'static, State>, end: u64) {
    kept.turn = kept.turn.wrapping_add(1);
    kept.end = end;
    let turn = kept.turn;
    drop(kept);
    CHANGED.notify_all();
    if end != 0 {
        aside("quiet time", move || wait(turn));
    }
}

/// `message` goes to `window` when the time is over; one that was going when the app ended goes on.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_quiet_open(path: *const u16, len: usize, window: *mut c_void, message: u32) {
    let mut kept = state();
    (kept.file, kept.window, kept.message) = (string(path, len).into(), window as isize, message);
    let end = std::fs::read_to_string(&kept.file).ok().and_then(|text| text.trim().parse().ok()).unwrap_or(0);
    // More than two days ahead was not set here.
    let end = if end > now() + 48 * 3600 { 0 } else { end };
    begin(kept, end);
}

/// Minutes from now; 0: no end is waited for any more.
#[no_mangle]
pub extern "C" fn otb_quiet_for(minutes: i32) {
    let mut kept = state();
    let end = if minutes > 0 { now() + minutes as u64 * 60 } else { 0 };
    if end == 0 && kept.end == 0 {
        return;
    }
    kept.end = end;
    kept.keep();
    begin(kept, end);
}

/// "50분 남음"; empty without an end.
#[no_mangle]
pub extern "C" fn otb_quiet_words(lang: i32) -> OtbText {
    let end = state().end;
    let left = end.saturating_sub(now()).div_ceil(60) as i32;
    if end == 0 || left == 0 { OtbText::EMPTY } else { words(left, lang).into() }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kept_over_a_start() {
        let file = std::env::temp_dir().join(format!("otb-quiet-{}", std::process::id()));
        let path: Vec<u16> = file.to_string_lossy().encode_utf16().collect();
        let open = || unsafe { otb_quiet_open(path.as_ptr(), path.len(), core::ptr::null_mut(), 0) };
        open();
        assert_eq!(state().end, 0);
        otb_quiet_for(60);
        let end = state().end;
        assert!(end >= now() + 3590 && std::fs::read_to_string(&file).unwrap() == end.to_string());
        state().end = 0;
        open();
        assert_eq!(state().end, end);
        otb_quiet_for(0);
        assert!(state().end == 0 && !file.exists());
        // One that ended while the app was away is over at once.
        std::fs::write(&file, (now() - 100).to_string()).unwrap();
        open();
        for _ in 0..100 {
            if state().end == 0 {
                break;
            }
            std::thread::sleep(Duration::from_millis(10));
        }
        assert!(state().end == 0 && !file.exists());
        std::fs::write(&file, "99999999999").unwrap();
        open();
        assert_eq!(state().end, 0);
        let _ = std::fs::remove_file(&file);
    }
}
