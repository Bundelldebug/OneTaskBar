//! Tells for a moment that Caps Lock, Num Lock or Scroll Lock went on or off.

use crate::ffi::say;
use crate::files::aside;
use crate::pick::tell;
use std::time::Duration;
use windows::Win32::Foundation::POINT;
use windows::Win32::UI::Input::KeyboardAndMouse::GetKeyState;
use windows::Win32::UI::WindowsAndMessaging::GetCursorPos;

fn words(key: i32, on: bool, lang: i32) -> Option<String> {
    let name = match key {
        0x14 => "Caps Lock",
        0x90 => "Num Lock",
        0x91 => "Scroll Lock",
        _ => return None,
    };
    Some(format!("{name} {}", if on { say(lang, ["켜짐", "on", "オン", "开"]) } else { say(lang, ["꺼짐", "off", "オフ", "关"]) }))
}

fn show(key: i32, on: bool, lang: i32) {
    let Some(words) = words(key, on, lang) else { return };
    let mut near = POINT::default();
    let _ = unsafe { GetCursorPos(&mut near) };
    tell(&words, Some(if on { 0x34C759 } else { 0x7A828C }), near, 900);
}

/// After `key` was let go. On a thread of its own, whose view of the keyboard starts with how the keys are now.
#[no_mangle]
pub extern "C" fn otb_lock_key(key: i32, lang: i32) {
    aside("lock key", move || {
        std::thread::sleep(Duration::from_millis(30));
        show(key, unsafe { GetKeyState(key) } & 1 != 0, lang);
    });
}

/// For the checks: the same words without a key.
#[no_mangle]
pub extern "C" fn otb_lock_key_probe(key: i32, on: bool, lang: i32) {
    aside("lock key", move || show(key, on, lang));
}

#[cfg(test)]
mod tests {
    #[test]
    fn names() {
        assert_eq!(super::words(0x14, true, 0).as_deref(), Some("Caps Lock 켜짐"));
        assert_eq!(super::words(0x90, false, 1).as_deref(), Some("Num Lock off"));
        assert!(super::words(0x41, true, 0).is_none());
    }
}
