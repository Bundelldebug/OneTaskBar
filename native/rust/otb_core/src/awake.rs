//! Keeps the screen on, for as long as asked or until it is ended. A thread of its own holds the request; it sleeps
//! until the time is up.

use crate::ffi::{say, OtbText};
use crate::files::aside;
use std::sync::{Condvar, Mutex};
use std::time::{Duration, Instant};
use windows::Win32::System::Power::{SetThreadExecutionState, ES_CONTINUOUS, ES_DISPLAY_REQUIRED, ES_SYSTEM_REQUIRED};

#[derive(Clone, Copy, PartialEq)]
enum Wish {
    Off,
    Always,
    Until(Instant),
}

struct State {
    turn: u32,
    wish: Wish,
}

static STATE: Mutex<State> = Mutex::new(State { turn: 0, wish: Wish::Off });
static CHANGED: Condvar = Condvar::new();

fn state() -> std::sync::MutexGuard<'static, State> {
    STATE.lock().unwrap_or_else(|broken| broken.into_inner())
}

fn hold(turn: u32) {
    let held = unsafe { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) }.0 != 0;
    let mut now = state();
    while held && now.turn == turn {
        now = match now.wish {
            Wish::Off => break,
            Wish::Always => CHANGED.wait(now).unwrap_or_else(|broken| broken.into_inner()),
            Wish::Until(end) => {
                let left = end.saturating_duration_since(Instant::now());
                if left.is_zero() {
                    break;
                }
                CHANGED.wait_timeout(now, left).unwrap_or_else(|broken| broken.into_inner()).0
            }
        };
    }
    if now.turn == turn {
        now.wish = Wish::Off;
    }
    drop(now);
    unsafe { SetThreadExecutionState(ES_CONTINUOUS) };
}

/// Minutes, 0 to end it, less than 0 for as long as the app runs.
#[no_mangle]
pub extern "C" fn otb_awake_set(minutes: i32) -> bool {
    let mut now = state();
    now.turn = now.turn.wrapping_add(1);
    now.wish = match minutes {
        0 => Wish::Off,
        1.. => Wish::Until(Instant::now() + Duration::from_secs(minutes as u64 * 60)),
        _ => Wish::Always,
    };
    CHANGED.notify_all();
    let turn = now.turn;
    if minutes != 0 && !aside("keep awake", move || hold(turn)) {
        now.wish = Wish::Off;
        return false;
    }
    true
}

fn left(wish: Wish) -> i32 {
    match wish {
        Wish::Off => 0,
        Wish::Always => -1,
        Wish::Until(end) => end.saturating_duration_since(Instant::now()).as_secs().div_ceil(60) as i32,
    }
}

/// The minutes left, less than 0 without an end, 0 when it is off.
#[no_mangle]
pub extern "C" fn otb_awake_left() -> i32 {
    left(state().wish)
}

pub fn words(minutes: i32, lang: i32) -> String {
    let (hours, rest) = (minutes / 60, minutes % 60);
    let hour = say(lang, ["시간", " h", "時間", "小时"]);
    let minute = say(lang, ["분", " min", "分", "分钟"]);
    let time = match (hours, rest) {
        (0, _) => format!("{rest}{minute}"),
        (_, 0) => format!("{hours}{hour}"),
        _ => format!("{hours}{hour} {rest}{minute}"),
    };
    match lang {
        1 => format!("{time} left"),
        2 => format!("残り {time}"),
        3 => format!("剩余 {time}"),
        _ => format!("{time} 남음"),
    }
}

/// "1시간 20분 남음"; empty when it is off or has no end.
#[no_mangle]
pub extern "C" fn otb_awake_words(lang: i32) -> OtbText {
    let minutes = otb_awake_left();
    OtbText::from(if minutes > 0 { words(minutes, lang) } else { String::new() })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn told_in_words() {
        assert_eq!(words(80, 0), "1시간 20분 남음");
        assert_eq!((words(120, 1), words(5, 3)), ("2 h left".into(), "剩余 5分钟".into()));
    }

    #[test]
    fn on_and_off() {
        assert!(otb_awake_set(30) && (29..=30).contains(&otb_awake_left()));
        assert!(otb_awake_set(-1) && otb_awake_left() == -1);
        assert!(otb_awake_set(0) && otb_awake_left() == 0);
        assert_eq!(left(Wish::Until(Instant::now())), 0);
    }
}
