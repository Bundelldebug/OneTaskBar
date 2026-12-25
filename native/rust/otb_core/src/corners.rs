//! Something happens when the pointer rests in a corner of the screen. The pointer's place is looked at ten times a
//! second while the mouse is in use and seldom otherwise; no window lies in the corners, which stay free to be clicked.

use crate::files::aside;
use core::ffi::c_void;
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Duration;
use windows::Win32::Foundation::{HWND, LPARAM, POINT, RECT, WPARAM};
use windows::Win32::Graphics::Gdi::{GetMonitorInfoW, MonitorFromPoint, MONITORINFO, MONITOR_DEFAULTTONEAREST, MONITOR_DEFAULTTONULL};
use windows::Win32::UI::Input::KeyboardAndMouse::{GetAsyncKeyState, VK_LBUTTON, VK_MBUTTON, VK_RBUTTON};
use windows::Win32::UI::WindowsAndMessaging::{GetCursorPos, IsWindow, PostMessageW};

/// Changes with every setting: the thread of an earlier one ends.
static TURN: AtomicU32 = AtomicU32::new(0);

const NEAR: i32 = 2;
/// Looks in a row that find the pointer there, a tenth of a second apart.
const REST: u32 = 3;

/// 0 top left, 1 top right, 2 bottom left, 3 bottom right.
fn corner(at: POINT, screen: RECT) -> Option<usize> {
    let (left, right) = (at.x < screen.left + NEAR, at.x >= screen.right - NEAR);
    let (top, bottom) = (at.y < screen.top + NEAR, at.y >= screen.bottom - NEAR);
    match (left, right, top, bottom) {
        (true, _, true, _) => Some(0),
        (_, true, true, _) => Some(1),
        (true, _, _, true) => Some(2),
        (_, true, _, true) => Some(3),
        _ => None,
    }
}

/// Counts how long the pointer has rested in a corner; answers the corner once for each visit.
#[derive(Default)]
struct Rest {
    here: Option<usize>,
    looks: u32,
}

impl Rest {
    fn look(&mut self, now: Option<usize>, pressed: bool) -> Option<usize> {
        if now != self.here {
            *self = Rest { here: now, looks: 0 };
        }
        if pressed {
            // A press or a drag that ends here is something else, for the whole visit.
            self.looks = REST + 1;
        }
        let corner = self.here?;
        self.looks = (self.looks + 1).min(REST + 1);
        (self.looks == REST).then_some(corner)
    }
}

/// The corner the pointer is in, but not one where another screen goes on: the pointer passes there.
fn under_pointer(at: POINT) -> Option<usize> {
    unsafe {
        let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
        if !GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mut info).as_bool() {
            return None;
        }
        let found = corner(at, info.rcMonitor)?;
        let (x, y) = (if found % 2 == 0 { info.rcMonitor.left - 1 } else { info.rcMonitor.right }, if found < 2 { info.rcMonitor.top - 1 } else { info.rcMonitor.bottom });
        let open = |x: i32, y: i32| !MonitorFromPoint(POINT { x, y }, MONITOR_DEFAULTTONULL).is_invalid();
        (!open(x, at.y) && !open(at.x, y)).then_some(found)
    }
}

fn watch(turn: u32, window: isize, message: u32, command: usize, actions: [i32; 4]) {
    let (mut rest, mut last, mut still) = (Rest::default(), POINT::default(), 0u32);
    while TURN.load(Ordering::Acquire) == turn {
        // After two seconds without a movement five looks a second are left out of ten, then all but two.
        std::thread::sleep(Duration::from_millis(if still < 20 { 100 } else { 400 }));
        unsafe {
            if !IsWindow(Some(HWND(window as *mut c_void))).as_bool() {
                return;
            }
            let mut at = POINT::default();
            if GetCursorPos(&mut at).is_err() {
                continue;
            }
            still = if at == last { still.saturating_add(1) } else { 0 };
            last = at;
            let now = under_pointer(at).filter(|corner| actions[*corner] != 0);
            let pressed = now.is_some() && [VK_LBUTTON, VK_RBUTTON, VK_MBUTTON].iter().any(|key| GetAsyncKeyState(key.0.into()) < 0);
            if let Some(corner) = rest.look(now, pressed) {
                let _ = PostMessageW(Some(HWND(window as *mut c_void)), message, WPARAM(command), LPARAM(actions[corner] as isize));
            }
        }
    }
}

/// Posts `message` with `command` and the corner's action to `window`. All four 0: nothing is watched.
///
/// # Safety
/// `actions` holds four numbers.
#[no_mangle]
pub unsafe extern "C" fn otb_corners_set(window: *mut c_void, message: u32, command: usize, actions: *const i32) {
    let turn = TURN.fetch_add(1, Ordering::AcqRel) + 1;
    let Some(actions) = (actions as *const [i32; 4]).as_ref().copied() else { return };
    if window.is_null() || actions == [0; 4] {
        return;
    }
    let window = window as isize;
    aside("screen corners", move || watch(turn, window, message, command, actions));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn corners_of_a_screen() {
        let screen = RECT { left: -1920, top: 0, right: 0, bottom: 1080 };
        let at = |x, y| corner(POINT { x, y }, screen);
        assert_eq!([at(-1920, 0), at(-1, 1), at(-1919, 1079), at(-2, 1078)], [Some(0), Some(1), Some(2), Some(3)]);
        assert_eq!([at(-1917, 0), at(-900, 0), at(-1, 500)], [None; 3]);
    }

    #[test]
    fn once_for_each_visit() {
        let mut rest = Rest::default();
        let looks: Vec<_> = [None, Some(1), Some(1), Some(1), Some(1), Some(1), None, Some(1), Some(1), Some(1)].into_iter().map(|now| rest.look(now, false)).collect();
        assert_eq!(looks.iter().filter(|look| look.is_some()).count(), 2);
        assert_eq!((looks[3], looks[9]), (Some(1), Some(1)));
        let mut pressed = Rest::default();
        assert!(pressed.look(Some(0), true).is_none() && (0..10).all(|_| pressed.look(Some(0), false).is_none()));
        // Passing from one corner to another starts afresh.
        let mut moved = Rest::default();
        moved.look(Some(0), false);
        moved.look(Some(0), false);
        assert!(moved.look(Some(2), false).is_none());
    }
}
