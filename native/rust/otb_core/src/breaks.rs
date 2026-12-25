//! Two quiet reminders at the bottom of the screen: to rest after using the PC for long, and that the battery is full
//! enough or nearly empty. One thread looks twice a minute, and only while one of them is wanted.

use crate::ffi::say;
use crate::files::aside;
use crate::pick::tell;
use std::sync::{Condvar, Mutex};
use std::time::Duration;
use windows::Win32::Foundation::POINT;
use windows::Win32::System::Power::{GetSystemPowerStatus, SYSTEM_POWER_STATUS};
use windows::Win32::System::SystemInformation::GetTickCount;
use windows::Win32::UI::Input::KeyboardAndMouse::{GetLastInputInfo, LASTINPUTINFO};
use windows::Win32::UI::Shell::{SHQueryUserNotificationState, QUNS_BUSY, QUNS_NOT_PRESENT, QUNS_PRESENTATION_MODE, QUNS_RUNNING_D3D_FULL_SCREEN};
use windows::Win32::UI::WindowsAndMessaging::GetCursorPos;

const LOOK: u32 = 30;
/// This long without a key or the mouse is a rest.
const RESTED: u32 = 5 * 60;

#[derive(Clone, Copy, Default, PartialEq)]
struct Wish {
    rest: u32, // minutes, 0 for off
    full: i32, // hundredths, 0 for off
    empty: i32,
    lang: i32,
}

struct State {
    turn: u32,
    wish: Wish,
}

static STATE: Mutex<State> = Mutex::new(State { turn: 0, wish: Wish { rest: 0, full: 0, empty: 0, lang: 0 } });
static CHANGED: Condvar = Condvar::new();

/// How long the PC has been used without a rest, in seconds.
#[derive(Default)]
struct Use {
    seconds: u32,
    told: u32,
}

impl Use {
    /// The minutes in use when it is time to say so; `busy`: something fills the screen, it is said afterwards.
    fn look(&mut self, passed: u32, idle: u32, every: u32, busy: bool) -> Option<u32> {
        // Far longer than the pause: the PC slept.
        if idle >= RESTED || passed >= RESTED {
            *self = Use::default();
            return None;
        }
        self.seconds += passed;
        if every == 0 || busy || self.seconds < self.told + every * 60 {
            return None;
        }
        self.told = self.seconds;
        Some(self.seconds / 60)
    }
}

/// Says each once, until the battery has moved away from the mark again.
#[derive(Default)]
struct Charge {
    full: bool,
    empty: bool,
}

impl Charge {
    fn look(&mut self, level: i32, plugged: bool, wish: &Wish) -> Option<bool> {
        if wish.full == 0 || !plugged || level < wish.full - 3 {
            self.full = false;
        }
        if wish.empty == 0 || plugged || level > wish.empty + 3 {
            self.empty = false;
        }
        if wish.full > 0 && plugged && level >= wish.full && !self.full {
            self.full = true;
            return Some(true);
        }
        if wish.empty > 0 && !plugged && level <= wish.empty && !self.empty {
            self.empty = true;
            return Some(false);
        }
        None
    }
}

/// The charge in hundredths and whether it is plugged in; none without a battery.
fn battery() -> Option<(i32, bool)> {
    let mut now = SYSTEM_POWER_STATUS::default();
    unsafe { GetSystemPowerStatus(&mut now) }.ok()?;
    (now.BatteryFlag & 128 == 0 && now.BatteryLifePercent <= 100).then_some((now.BatteryLifePercent.into(), now.ACLineStatus == 1))
}

fn idle_seconds() -> u32 {
    let mut last = LASTINPUTINFO { cbSize: size_of::<LASTINPUTINFO>() as u32, dwTime: 0 };
    if unsafe { GetLastInputInfo(&mut last) }.as_bool() { unsafe { GetTickCount() }.wrapping_sub(last.dwTime) / 1000 } else { 0 }
}

fn busy() -> bool {
    unsafe { SHQueryUserNotificationState() }.is_ok_and(|now| [QUNS_BUSY, QUNS_NOT_PRESENT, QUNS_PRESENTATION_MODE, QUNS_RUNNING_D3D_FULL_SCREEN].contains(&now))
}

fn rest_words(minutes: u32, lang: i32) -> String {
    match lang {
        1 => format!("{minutes} minutes without a break. Time for a short rest"),
        2 => format!("{minutes} 分間続けて使っています。少し休みましょう"),
        3 => format!("已连续使用 {minutes} 分钟，休息一下吧"),
        _ => format!("{minutes}분 동안 쉬지 않고 썼어요. 잠깐 쉬어 가세요"),
    }
}

fn battery_words(level: i32, full: bool, lang: i32) -> String {
    let tail = if full {
        say(lang, ["충전기를 빼도 좋아요", "You can unplug the charger", "充電器を外しても大丈夫です", "可以拔下充电器了"])
    } else {
        say(lang, ["충전기를 연결하세요", "Plug in the charger", "充電器を接続してください", "请连接充电器"])
    };
    format!("{} {level}% · {tail}", say(lang, ["배터리", "Battery", "バッテリー", "电池"]))
}

fn show(words: String, colour: u32) {
    aside("reminder", move || {
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        tell(&words, Some(colour), near, 7000);
    });
}

fn watch(turn: u32) {
    let (mut using, mut charge, mut before) = (Use::default(), Charge::default(), unsafe { GetTickCount() });
    loop {
        let wish = {
            let now = STATE.lock().unwrap_or_else(|broken| broken.into_inner());
            if now.turn != turn {
                return;
            }
            let now = CHANGED.wait_timeout(now, Duration::from_secs(LOOK.into())).unwrap_or_else(|broken| broken.into_inner()).0;
            if now.turn != turn {
                return;
            }
            now.wish
        };
        let now = unsafe { GetTickCount() };
        let passed = now.wrapping_sub(before) / 1000;
        before = now;
        if let Some(minutes) = using.look(passed, idle_seconds(), wish.rest, wish.rest > 0 && busy()) {
            show(rest_words(minutes, wish.lang), 0x34C759);
        }
        if wish.full > 0 || wish.empty > 0 {
            if let Some((level, plugged)) = battery() {
                if let Some(full) = charge.look(level, plugged, &wish) {
                    show(battery_words(level, full, wish.lang), if full { 0x34C759 } else { 0xFF6B5B });
                }
            }
        }
    }
}

/// `rest`: minutes of use before a rest is suggested; `full` and `empty`: hundredths of the battery. 0 for off.
#[no_mangle]
pub extern "C" fn otb_reminders_set(rest: i32, full: i32, empty: i32, lang: i32) {
    let wish = Wish { rest: rest.max(0) as u32, full: full.clamp(0, 100), empty: empty.clamp(0, 99), lang };
    let mut now = STATE.lock().unwrap_or_else(|broken| broken.into_inner());
    if now.wish == wish {
        return;
    }
    now.turn = now.turn.wrapping_add(1);
    now.wish = wish;
    CHANGED.notify_all();
    let turn = now.turn;
    if wish.rest > 0 || wish.full > 0 || wish.empty > 0 {
        aside("reminders", move || watch(turn));
    }
}

/// For the checks and the settings: shows one as it will look; 0 rest, 1 charged, 2 nearly empty.
#[no_mangle]
pub extern "C" fn otb_reminder_show(kind: i32, value: i32, lang: i32) {
    match kind {
        0 => show(rest_words(value.max(0) as u32, lang), 0x34C759),
        _ => show(battery_words(value, kind == 1, lang), if kind == 1 { 0x34C759 } else { 0xFF6B5B }),
    }
}

/// Whether this PC has a battery.
#[no_mangle]
pub extern "C" fn otb_has_battery() -> bool {
    battery().is_some()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_rest_is_suggested_again_and_again() {
        let mut using = Use::default();
        let told: Vec<_> = (0..240).filter_map(|_| using.look(30, 2, 50, false)).collect();
        assert_eq!(told, [50, 100]);
        assert!(using.look(30, RESTED, 50, false).is_none() && using.seconds == 0);
        // Nothing over a film or a game; right after it.
        assert!((0..200).all(|_| using.look(30, 0, 50, true).is_none()));
        assert_eq!(using.look(30, 0, 50, false), Some(100));
        assert!(using.look(3600, 0, 50, false).is_none() && using.seconds == 0);
    }

    #[test]
    fn a_mark_is_told_once() {
        let wish = Wish { full: 80, empty: 20, ..Wish::default() };
        let mut charge = Charge::default();
        let told: Vec<_> = [(78, true), (80, true), (81, true), (79, true), (80, true), (70, true), (80, true)].map(|(level, plugged)| charge.look(level, plugged, &wish)).into();
        assert_eq!(told, [None, Some(true), None, None, None, None, Some(true)]);
        assert_eq!([(20, false), (19, false), (19, true), (19, false)].map(|(level, plugged)| charge.look(level, plugged, &wish)), [Some(false), None, None, Some(false)]);
        assert!(charge.look(100, true, &Wish::default()).is_none());
    }

    #[test]
    fn words() {
        assert_eq!(battery_words(80, true, 0), "배터리 80% · 충전기를 빼도 좋아요");
        assert_eq!(rest_words(50, 1), "50 minutes without a break. Time for a short rest");
    }
}
