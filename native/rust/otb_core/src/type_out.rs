//! Types a copied line key by key, for a field that takes no pasting (a remote screen, a setup form). It stops as soon
//! as another window comes to the front or Esc is pressed.

use crate::ffi::slice;
use crate::files::aside;
use core::ffi::c_void;
use std::time::Duration;
use windows::Win32::Foundation::HWND;
use windows::Win32::UI::Input::KeyboardAndMouse::{
    GetAsyncKeyState, SendInput, INPUT, INPUT_0, INPUT_KEYBOARD, KEYBDINPUT, KEYBD_EVENT_FLAGS, KEYEVENTF_KEYUP, KEYEVENTF_UNICODE, VK_CONTROL, VK_ESCAPE, VK_LWIN, VK_MENU, VK_RWIN, VK_SHIFT,
};
use windows::Win32::UI::WindowsAndMessaging::GetForegroundWindow;

const MOST: usize = 2000;

/// One line without anything a field would act on, such as Enter or Tab.
fn typeable(text: &[u16]) -> bool {
    !text.is_empty() && text.len() <= MOST && text.iter().all(|unit| *unit >= 0x20 && *unit != 0x7F && !(0x80..0xA0).contains(unit))
}

fn stroke(unit: u16, up: bool) -> INPUT {
    let flags = if up { KEYEVENTF_UNICODE | KEYEVENTF_KEYUP } else { KEYEVENTF_UNICODE | KEYBD_EVENT_FLAGS(0) };
    INPUT { r#type: INPUT_KEYBOARD, Anonymous: INPUT_0 { ki: KEYBDINPUT { wScan: unit, dwFlags: flags, ..Default::default() } } }
}

/// The two halves of a character outside the first plane go together.
fn strokes(text: &[u16]) -> Vec<Vec<INPUT>> {
    let mut all: Vec<Vec<INPUT>> = Vec::new();
    for unit in text {
        let pair = [stroke(*unit, false), stroke(*unit, true)];
        match all.last_mut() {
            Some(last) if (0xDC00..0xE000).contains(unit) => last.extend(pair),
            _ => all.push(pair.into()),
        }
    }
    all
}

/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_type_out_can(text: *const u16, len: usize) -> bool {
    typeable(slice(text, len))
}

/// Into `window`, once it is in front.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_type_out(text: *const u16, len: usize, window: *mut c_void) {
    let text = slice(text, len).to_vec();
    if window.is_null() || !typeable(&text) {
        return;
    }
    let window = window as isize;
    aside("type out", move || {
        let front = || unsafe { GetForegroundWindow() } == HWND(window as *mut c_void);
        let held = |key: u16| unsafe { GetAsyncKeyState(key.into()) } < 0;
        // With a key still held the letters would be shortcuts.
        let ready = (0..60).any(|_| {
            std::thread::sleep(Duration::from_millis(50));
            front() && ![VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN].iter().any(|key| held(key.0))
        });
        if !ready {
            return;
        }
        for part in strokes(&text) {
            if !front() || held(VK_ESCAPE.0) || unsafe { SendInput(&part, size_of::<INPUT>() as i32) } == 0 {
                return;
            }
            std::thread::sleep(Duration::from_millis(8));
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn one_line_and_whole_characters() {
        let units = |text: &str| text.encode_utf16().collect::<Vec<_>>();
        assert!(typeable(&units("암호 a1!")) && !typeable(&units("a\nb")) && !typeable(&units("a\tb")) && !typeable(&[]) && !typeable(&vec![65; MOST + 1]));
        let made = strokes(&units("가😀b"));
        assert_eq!(made.iter().map(Vec::len).collect::<Vec<_>>(), [2, 4, 2]);
        assert_eq!(unsafe { made[0][0].Anonymous.ki.wScan }, 0xAC00);
    }
}
