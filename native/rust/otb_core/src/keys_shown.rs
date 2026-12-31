//! The shortcuts being pressed, shown at the bottom of the screen, for showing something to others or recording it. What
//! is merely typed is never shown, looked at further or kept: only keys held together with Ctrl, Alt or Win, and the
//! function keys.

use crate::files::aside;
use crate::pick::tell;
use std::sync::atomic::{AtomicU32, Ordering};
use windows::Win32::Foundation::{LPARAM, LRESULT, POINT, WPARAM};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::Input::KeyboardAndMouse::GetAsyncKeyState;
use windows::Win32::UI::WindowsAndMessaging::*;

const CTRL: u32 = 1;
const ALT: u32 = 2;
const SHIFT: u32 = 4;
const WIN: u32 = 8;

static THREAD: AtomicU32 = AtomicU32::new(0);
static TURN: AtomicU32 = AtomicU32::new(0);
/// The held keys, and the shortcut on the screen.
static HELD: AtomicU32 = AtomicU32::new(0);

fn holder(key: u32) -> u32 {
    match key {
        0x11 | 0xA2 | 0xA3 => CTRL,
        0x12 | 0xA4 | 0xA5 => ALT,
        0x10 | 0xA0 | 0xA1 => SHIFT,
        0x5B | 0x5C => WIN,
        _ => 0,
    }
}

/// What is really held. A key let go on the lock screen or over an administrator's window is not told to the hook: from
/// then on typed letters, a password too, would look like shortcuts.
fn still(held: u32, down: impl Fn(i32) -> bool) -> u32 {
    [(CTRL, &[0x11][..]), (ALT, &[0x12]), (SHIFT, &[0x10]), (WIN, &[0x5B, 0x5C])].iter().filter(|(bit, keys)| held & bit != 0 && keys.iter().any(|key| down(*key))).map(|(bit, _)| bit).sum()
}

fn name(key: u32) -> Option<String> {
    Some(match key {
        0x30..=0x39 | 0x41..=0x5A => char::from(key as u8).to_string(),
        0x60..=0x69 => format!("Num {}", key - 0x60),
        0x70..=0x87 => format!("F{}", key - 0x6F),
        _ => match key {
            0x08 => "Backspace",
            0x09 => "Tab",
            0x0D => "Enter",
            0x1B => "Esc",
            0x20 => "Space",
            0x21 => "Page Up",
            0x22 => "Page Down",
            0x23 => "End",
            0x24 => "Home",
            0x25 => "←",
            0x26 => "↑",
            0x27 => "→",
            0x28 => "↓",
            0x2C => "Print Screen",
            0x2D => "Insert",
            0x2E => "Delete",
            0xBA => ";",
            0xBB => "+",
            0xBC => ",",
            0xBD => "-",
            0xBE => ".",
            0xBF => "/",
            0xC0 => "`",
            0xDB => "[",
            0xDC => "\\",
            0xDD => "]",
            0xDE => "'",
            _ => return None,
        }
        .into(),
    })
}

/// "Ctrl + Shift + T"; none for what is typed. Ctrl and Alt together are AltGr on many keyboards, which types.
fn words(held: u32, key: u32) -> Option<String> {
    let own = (0x70..=0x87).contains(&key);
    if held & (CTRL | ALT | WIN) == 0 && !own {
        return None;
    }
    if held & (CTRL | ALT) == CTRL | ALT && !own && !(0x08..=0x2E).contains(&key) {
        return None;
    }
    let key = name(key)?;
    let mut parts: Vec<&str> = [(WIN, "Win"), (CTRL, "Ctrl"), (ALT, "Alt"), (SHIFT, "Shift")].iter().filter(|(bit, _)| held & bit != 0).map(|(_, name)| *name).collect();
    parts.push(&key);
    Some(parts.join(" + "))
}

fn show(words: String) {
    aside("shown keys", move || {
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        tell(&words, None, near, 1100);
    });
}

unsafe extern "system" fn pressed(code: i32, w: WPARAM, l: LPARAM) -> LRESULT {
    if code >= 0 {
        if let Some(facts) = (l.0 as *const KBDLLHOOKSTRUCT).as_ref() {
            static LAST: AtomicU32 = AtomicU32::new(0);
            let down = [WM_KEYDOWN, WM_SYSKEYDOWN].contains(&(w.0 as u32));
            let bit = holder(facts.vkCode);
            if bit != 0 {
                if down { HELD.fetch_or(bit, Ordering::AcqRel) } else { HELD.fetch_and(!bit, Ordering::AcqRel) };
            } else if !down {
                LAST.store(0, Ordering::Release);
            // Held down it repeats: said once.
            } else if LAST.swap(facts.vkCode, Ordering::AcqRel) != facts.vkCode {
                let held = still(HELD.load(Ordering::Acquire), |key| GetAsyncKeyState(key) < 0);
                HELD.store(held, Ordering::Release);
                if let Some(words) = words(held, facts.vkCode) {
                    show(words);
                }
            }
        }
    }
    CallNextHookEx(None, code, w, l)
}

fn listen(turn: u32) {
    unsafe {
        // Makes the thread's queue, so that the word to end reaches it.
        let mut message = MSG::default();
        let _ = PeekMessageW(&mut message, None, WM_USER, WM_USER, PM_NOREMOVE);
        THREAD.store(GetCurrentThreadId(), Ordering::SeqCst);
        if TURN.load(Ordering::SeqCst) != turn {
            let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
            return;
        }
        HELD.store(0, Ordering::Release);
        let hook = GetModuleHandleW(None).ok().and_then(|module| SetWindowsHookExW(WH_KEYBOARD_LL, Some(pressed), Some(module.into()), 0).ok());
        while TURN.load(Ordering::SeqCst) == turn && GetMessageW(&mut message, None, 0, 0).0 > 0 {}
        if let Some(hook) = hook {
            let _ = UnhookWindowsHookEx(hook);
        }
        let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
    }
}

#[no_mangle]
pub extern "C" fn otb_keys_shown_set(wanted: bool) {
    static ON: AtomicU32 = AtomicU32::new(0);
    if ON.swap(wanted.into(), Ordering::AcqRel) == u32::from(wanted) {
        return;
    }
    let turn = TURN.fetch_add(1, Ordering::SeqCst) + 1;
    let thread = THREAD.load(Ordering::SeqCst);
    if thread != 0 {
        let _ = unsafe { PostThreadMessageW(thread, WM_QUIT, WPARAM(0), LPARAM(0)) };
    }
    if wanted {
        aside("key words", move || listen(turn));
    }
}

/// For the checks: what a key would show, without one; false when it shows nothing.
#[no_mangle]
pub extern "C" fn otb_keys_shown_probe(held: u32, key: u32) -> bool {
    words(held, key).map(show).is_some()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shortcuts_only() {
        assert_eq!(words(CTRL | SHIFT, 0x54).as_deref(), Some("Ctrl + Shift + T"));
        assert_eq!(words(WIN, 0x25).as_deref(), Some("Win + ←"));
        assert_eq!(words(0, 0x74).as_deref(), Some("F5"));
        assert_eq!(words(CTRL | ALT, 0x2E).as_deref(), Some("Ctrl + Alt + Delete"));
        // Win was let go where the hook did not see it.
        assert_eq!((still(WIN | CTRL, |key| key == 0x11), still(WIN, |key| key == 0x5C), still(0, |_| true)), (CTRL, WIN, 0));
        // Typing, capitals and AltGr's letters.
        assert!([(0, 0x41), (SHIFT, 0x41), (CTRL | ALT, 0x51), (0, 0x0D), (CTRL, 0xE5)].iter().all(|(held, key)| words(*held, *key).is_none()));
    }
}
