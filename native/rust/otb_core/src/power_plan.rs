//! "30분 뒤 종료", "오후 11시에 절전": something this PC does later. The app counts it down as a live activity; when the
//! time is up it is done here.

use crate::ffi::{say, wide, OtbText};
use crate::files::{aside, otb_pc_task};
use windows::core::{PCWSTR, PWSTR};
use windows::Media::Control::{GlobalSystemMediaTransportControlsSessionManager as Sessions, GlobalSystemMediaTransportControlsSessionPlaybackStatus as Playback};
use windows::Win32::Foundation::{CloseHandle, HANDLE};
use windows::Win32::Security::{AdjustTokenPrivileges, LookupPrivilegeValueW, SE_PRIVILEGE_ENABLED, SE_SHUTDOWN_NAME, TOKEN_ADJUST_PRIVILEGES, TOKEN_PRIVILEGES, TOKEN_QUERY};
use windows::Win32::System::Com::{CoInitializeEx, CoUninitialize, COINIT_MULTITHREADED};
use windows::Win32::System::Shutdown::{AbortSystemShutdownW, InitiateSystemShutdownExW, SHTDN_REASON_FLAG_PLANNED};
use windows::Win32::System::SystemInformation::GetLocalTime;
use windows::Win32::System::Threading::{GetCurrentProcess, OpenProcessToken};

/// Windows shows its own notice this long before it shuts down or restarts, and the plan can still be called off.
const NOTICE: u32 = 60;
const MOST: f64 = 24. * 3600.;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Act {
    ShutDown,
    Restart,
    Sleep,
    Lock,
    ScreenOff,
    Quiet,
}

const ACTS: [(Act, &str, [&str; 4]); 6] = [
    (Act::ShutDown, "pc 끄기|컴퓨터 끄기|컴퓨터 종료|시스템 종료|pc 종료|종료|shut down|shutdown|シャットダウン|关机", ["PC 끄기", "Shut down", "シャットダウン", "关机"]),
    (Act::Restart, "다시 시작|재시작|재부팅|restart|reboot|再起動|重启", ["다시 시작", "Restart", "再起動", "重启"]),
    (Act::Sleep, "절전 모드|절전|잠자기|sleep|スリープ|睡眠", ["절전 모드", "Sleep", "スリープ", "睡眠"]),
    (Act::Lock, "화면 잠금|잠금|잠그기|lock|ロック|锁定", ["PC 잠그기", "Lock", "ロック", "锁定"]),
    (Act::ScreenOff, "화면 끄기|모니터 끄기|screen off|画面オフ|关闭屏幕", ["화면 끄기", "Screen off", "画面オフ", "关闭屏幕"]),
    (Act::Quiet, "음악 멈춤|음악 멈추기|음악 끄기|음악 정지|노래 멈춤|노래 끄기|노래 정지|영상 멈춤|영상 끄기|재생 멈춤|재생 정지|stop music|pause music|stop playback|音楽を停止|音楽停止|停止音乐|停止播放", ["재생 멈춤", "Stop playback", "再生を停止", "停止播放"]),
];

#[derive(Debug, PartialEq)]
pub struct Plan {
    pub act: Act,
    pub seconds: f64,
    pub words: String,
}

pub fn title(act: i32, lang: i32) -> &'static str {
    ACTS.iter().find(|(each, ..)| *each as i32 == act).map_or("", |(_, _, words)| say(lang, *words))
}

/// Seconds until the clock shows this time next. Without 오전 / 오후 an hour up to 12 is whichever comes first.
fn until(hour: u32, minute: u32, half: Option<bool>, now: u32) -> Option<f64> {
    if minute > 59 || hour > 23 || (half.is_some() && !(1..=12).contains(&hour)) {
        return None;
    }
    let ahead = |hour: u32| (hour * 3600 + minute * 60 + 86400 - now - 1) % 86400 + 1;
    let seconds = match half {
        Some(late) => ahead(hour % 12 + if late { 12 } else { 0 }),
        None if (1..=12).contains(&hour) => ahead(hour % 12).min(ahead(hour % 12 + 12)),
        None => ahead(hour),
    };
    Some(seconds.into())
}

/// "오후 11시 30분", "23:30", "11시", "11 pm", "11시 반".
fn clock(text: &str, now: u32) -> Option<f64> {
    let mut rest = text.trim();
    let mut half = None;
    for (word, late) in [("오전", false), ("오후", true), ("午前", false), ("午後", true), ("上午", false), ("下午", true)] {
        if let Some(after) = rest.strip_prefix(word) {
            (rest, half) = (after.trim(), Some(late));
        }
    }
    for (word, late) in [("am", false), ("pm", true)] {
        if let Some(before) = rest.strip_suffix(word) {
            if half.is_some() {
                return None;
            }
            (rest, half) = (before.trim(), Some(late));
        }
    }
    let digits = |text: &str| (!text.is_empty() && text.len() <= 2 && text.bytes().all(|b| b.is_ascii_digit())).then(|| text.parse::<u32>().ok()).flatten();
    if let Some((hour, minute)) = rest.split_once(':') {
        // Written out in full, "7:30" is still either half; "07:30" and "23:30" are not.
        let whole = hour.len() == 2 && half.is_none() && digits(hour)? < 13;
        return until(digits(hour)?, digits(minute).filter(|_| minute.len() == 2)?, half, now).map(|s| if whole { exact(hour, minute, now) } else { s });
    }
    if let Some((hour, minute)) = ["시", "時", "点"].iter().find_map(|word| rest.split_once(word)) {
        let minute = minute.trim();
        let minute = match minute {
            "" => 0,
            "반" | "半" => 30,
            _ => digits(minute.trim_end_matches(['분', '分']).trim())?,
        };
        return until(digits(hour.trim())?, minute, half, now);
    }
    // "11 pm": a bare number only with its half.
    half.and_then(|_| until(digits(rest)?, 0, half, now))
}

fn exact(hour: &str, minute: &str, now: u32) -> f64 {
    let at = hour.parse::<u32>().unwrap_or(0) * 3600 + minute.parse::<u32>().unwrap_or(0) * 60;
    ((at + 86400 - now - 1) % 86400 + 1).into()
}

/// `now` is the seconds since midnight; `length` reads "1시간 30분" and `spoken` says it.
pub fn plan(text: &str, now: u32, lang: i32, length: fn(&str) -> Option<f64>, spoken: fn(f64, i32) -> String) -> Option<Plan> {
    // The act is the first or the last word; the longest name of it that fits.
    let mut best: Option<(Act, &str, usize)> = None;
    for (act, names, _) in &ACTS {
        for name in names.split('|') {
            for rest in [text.strip_suffix(name), text.strip_prefix(name)].into_iter().flatten() {
                if best.is_none_or(|(_, _, size)| name.len() > size) {
                    best = Some((*act, rest.trim(), name.len()));
                }
            }
        }
    }
    let (act, when, _) = best?;
    let when = when.strip_prefix("예약").or_else(|| when.strip_suffix("예약")).unwrap_or(when).trim();
    if when.is_empty() {
        return None;
    }
    // A length needs its "뒤" or "in"; a clock time its "에", "at" or nothing.
    let later = ["뒤에", "후에", "뒤", "후", " later", "後に", "後", "后"].iter().find_map(|word| when.strip_suffix(word)).or_else(|| when.strip_prefix("in "));
    let (seconds, words) = if let Some(rest) = later {
        let rest = rest.trim();
        // A bare number would be minutes; here it has to say so.
        if rest.bytes().all(|b| b.is_ascii_digit() || b == b'.') {
            return None;
        }
        let seconds = length(rest)?;
        (seconds, spoken(seconds, lang))
    } else {
        let rest = when.strip_prefix("at ").or_else(|| when.strip_suffix('에')).or_else(|| when.strip_suffix('に')).unwrap_or(when);
        let seconds = clock(rest, now)?;
        // Said as the time it will be, so that a wrong half of the day is seen.
        let at = (now + seconds as u32) % 86400;
        (seconds, format!("{}:{:02}", at / 3600, at / 60 % 60))
    };
    if !(1. ..=MOST).contains(&seconds) {
        return None;
    }
    let name = title(act as i32, lang);
    let words = if later.is_some() {
        match lang {
            1 => format!("{name} in {words}"),
            2 => format!("{words}後に{name}"),
            3 => format!("{words}后{name}"),
            _ => format!("{words} 뒤 {name}"),
        }
    } else {
        match lang {
            1 => format!("{name} at {words}"),
            2 => format!("{words}に{name}"),
            3 => format!("{words} {name}"),
            _ => format!("{words}에 {name}"),
        }
    };
    Some(Plan { act, seconds, words })
}

/// "종료 취소": calls a plan off.
pub fn cancels(text: &str) -> bool {
    ["종료 취소", "종료 예약 취소", "예약 종료 취소", "예약 취소", "재시작 취소", "음악 멈춤 취소", "다시 시작 취소", "절전 취소", "cancel shutdown", "cancel restart", "シャットダウン取消", "取消关机"].contains(&text)
}

pub fn seconds_today() -> u32 {
    let now = unsafe { GetLocalTime() };
    u32::from(now.wHour) * 3600 + u32::from(now.wMinute) * 60 + u32::from(now.wSecond)
}

/// Windows lets a program shut down only after it asks for the right to.
fn may_shut_down() -> windows::core::Result<()> {
    unsafe {
        let mut token = HANDLE::default();
        OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &mut token)?;
        let mut rights = TOKEN_PRIVILEGES { PrivilegeCount: 1, ..Default::default() };
        rights.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        let done = LookupPrivilegeValueW(PCWSTR::null(), SE_SHUTDOWN_NAME, &mut rights.Privileges[0].Luid).and_then(|_| AdjustTokenPrivileges(token, false, Some(&rights), 0, None, None));
        let _ = CloseHandle(token);
        done
    }
}

/// Everything that plays and lets itself be paused; what is already still stays as it is.
fn quiet() -> windows::core::Result<()> {
    struct ComGuard(bool);
    impl Drop for ComGuard {
        fn drop(&mut self) {
            if self.0 {
                unsafe { CoUninitialize() };
            }
        }
    }
    let _com = ComGuard(unsafe { CoInitializeEx(None, COINIT_MULTITHREADED) }.is_ok());
    for session in Sessions::RequestAsync()?.join()?.GetSessions()? {
        if session.GetPlaybackInfo().and_then(|info| info.PlaybackStatus()) == Ok(Playback::Playing) {
            _ = session.TryPauseAsync().and_then(|asked| asked.join());
        }
    }
    Ok(())
}

/// The plan's time has come. Programs with unsaved work still ask, as from the Start menu.
#[no_mangle]
pub extern "C" fn otb_power_run(act: i32, lang: i32) {
    match act {
        0 | 1 => {
            aside("power plan", move || unsafe {
                let words = wide(say(lang, ["One TaskBar에서 예약했습니다. 검색에 '종료 취소'를 입력하면 멈춥니다.", "Planned in One TaskBar. Type \"cancel shutdown\" in its search to stop it.", "One TaskBar で予約されました。検索に「シャットダウン取消」と入力すると中止します。", "由 One TaskBar 预约。在搜索中输入“取消关机”即可停止。"]));
                if may_shut_down().is_ok() {
                    let _ = InitiateSystemShutdownExW(PCWSTR::null(), PCWSTR(words.as_ptr()), NOTICE, false, act == 1, SHTDN_REASON_FLAG_PLANNED);
                }
            });
        }
        2 => otb_pc_task(1),
        3 => otb_pc_task(0),
        4 => otb_pc_task(2),
        5 => _ = aside("stop playback", || _ = quiet()),
        _ => {}
    }
}

/// Stops a shutdown Windows is already giving notice of.
#[no_mangle]
pub extern "C" fn otb_power_cancel() {
    aside("power plan", || unsafe {
        if may_shut_down().is_ok() {
            let _ = AbortSystemShutdownW(PWSTR::null());
        }
    });
}

#[no_mangle]
pub extern "C" fn otb_power_title(act: i32, lang: i32) -> OtbText {
    title(act, lang).into()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::answers::{length, spoken};

    fn ask(text: &str) -> Option<(Act, f64, String)> {
        // 21:00:00
        plan(text, 21 * 3600, 0, length, spoken).map(|p| (p.act, p.seconds, p.words))
    }

    #[test]
    fn lengths_and_clocks() {
        for (text, act, seconds, words) in [
            ("30분 뒤 종료", Act::ShutDown, 1800., "30분 뒤 PC 끄기"),
            ("1시간 30분 후 컴퓨터 종료", Act::ShutDown, 5400., "1시간 30분 뒤 PC 끄기"),
            ("종료 예약 1시간 뒤", Act::ShutDown, 3600., "1시간 뒤 PC 끄기"),
            ("10분 뒤에 다시 시작", Act::Restart, 600., "10분 뒤 다시 시작"),
            ("sleep in 20 min", Act::Sleep, 1200., "20분 뒤 절전 모드"),
            ("오후 11시에 종료", Act::ShutDown, 7200., "23:00에 PC 끄기"),
            ("11시 종료", Act::ShutDown, 7200., "23:00에 PC 끄기"),
            ("11시 반에 절전", Act::Sleep, 9000., "23:30에 절전 모드"),
            ("23:30 종료", Act::ShutDown, 9000., "23:30에 PC 끄기"),
            ("07:30 재시작", Act::Restart, 37800., "7:30에 다시 시작"),
            ("shut down at 11 pm", Act::ShutDown, 7200., "23:00에 PC 끄기"),
            ("9시 종료", Act::ShutDown, 43200., "9:00에 PC 끄기"),
            ("5분 뒤 화면 끄기", Act::ScreenOff, 300., "5분 뒤 화면 끄기"),
            ("1시간 뒤 음악 멈춤", Act::Quiet, 3600., "1시간 뒤 재생 멈춤"),
            ("stop music in 20 min", Act::Quiet, 1200., "20분 뒤 재생 멈춤"),
            ("5분 뒤 화면 잠금", Act::Lock, 300., "5분 뒤 PC 잠그기"),
        ] {
            assert_eq!(ask(text), Some((act, seconds, words.into())), "{text}");
        }
    }

    #[test]
    fn not_plans() {
        for text in ["음악 끄기", "음악 멈춤 노래", "종료", "잠금", "30 종료", "3 뒤 종료", "25시 종료", "종료 버튼", "2일 뒤 종료", "프로그램 종료", "0분 뒤 종료", "30시간 뒤 종료", "sleep music", "13:7 종료", "오후 13시 종료"] {
            assert_eq!(ask(text), None, "{text}");
        }
        assert!(cancels("종료 취소") && !cancels("종료"));
    }
}
