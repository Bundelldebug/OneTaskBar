//! "음력 8월 15일", "4월 21일 음력", "오늘 음력": between the calendar and the lunar one, by Windows' own ICU (Korea's
//! dangi calendar, or the Chinese one for a Chinese interface). Nothing is asked of the network.

use crate::dates::{date_named, long_date, Day};
use crate::ffi::{say, wide};
use core::ffi::c_void;
use std::sync::OnceLock;
use windows::core::{s, w, PCSTR};
use windows::Win32::Foundation::FreeLibrary;
use windows::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryExW, LOAD_LIBRARY_SEARCH_SYSTEM32};

type Open = unsafe extern "C" fn(*const u16, i32, *const u8, i32, *mut i32) -> *mut c_void;
type Close = unsafe extern "C" fn(*mut c_void);
type Set = unsafe extern "C" fn(*mut c_void, f64, *mut i32);
type Get = unsafe extern "C" fn(*const c_void, i32, *mut i32) -> i32;

struct Icu {
    open: Open,
    close: Close,
    set: Set,
    get: Get,
}

/// Looked up when asked for: a Windows without it only has no answer here.
fn icu() -> Option<&'static Icu> {
    static FOUND: OnceLock<Option<Icu>> = OnceLock::new();
    FOUND
        .get_or_init(|| unsafe {
            let library = LoadLibraryExW(w!("icu.dll"), None, LOAD_LIBRARY_SEARCH_SYSTEM32).ok()?;
            let find = |name: PCSTR| GetProcAddress(library, name);
            let loaded = (|| {
                Some(Icu {
                    open: core::mem::transmute::<unsafe extern "system" fn() -> isize, Open>(find(s!("ucal_open"))?),
                    close: core::mem::transmute::<unsafe extern "system" fn() -> isize, Close>(find(s!("ucal_close"))?),
                    set: core::mem::transmute::<unsafe extern "system" fn() -> isize, Set>(find(s!("ucal_setMillis"))?),
                    get: core::mem::transmute::<unsafe extern "system" fn() -> isize, Get>(find(s!("ucal_get"))?),
                })
            })();
            if loaded.is_none() {
                let _ = FreeLibrary(library);
            }
            loaded
        })
        .as_ref()
}

pub struct Calendar(&'static Icu, *mut c_void);

impl Drop for Calendar {
    fn drop(&mut self) {
        unsafe { (self.0.close)(self.1) }
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Lunar {
    pub month: u32,
    pub day: u32,
    pub again: bool, // the leap month, which repeats the one before
}

impl Calendar {
    pub fn new(lang: i32) -> Option<Calendar> {
        let icu = icu()?;
        let locale: &[u8] = if lang == 3 { b"zh_CN@calendar=chinese\0" } else { b"ko_KR@calendar=dangi\0" };
        let mut status = 0;
        let made = unsafe { (icu.open)(wide("UTC").as_ptr(), -1, locale.as_ptr(), 0, &mut status) };
        (!made.is_null()).then(|| Calendar(icu, made)).filter(|_| status <= 0)
    }

    fn of(&self, day: i64) -> Option<Lunar> {
        let mut status = 0;
        unsafe {
            // Noon, away from either edge of the day.
            (self.0.set)(self.1, day as f64 * 86_400_000. + 43_200_000., &mut status);
            let read = |field, status: &mut i32| (self.0.get)(self.1, field, status);
            let found = Lunar { month: read(2, &mut status) as u32 + 1, day: read(5, &mut status) as u32, again: read(22, &mut status) != 0 };
            (status <= 0).then_some(found)
        }
    }

    /// The first day from `from` on with this lunar date, within `most` days.
    pub fn find(&self, wanted: Lunar, from: i64, most: i64) -> Option<i64> {
        let mut day = from;
        while day < from + most {
            let now = self.of(day)?;
            if now == wanted {
                return Some(day);
            }
            // On to the wanted day of this month, or the first of the next one.
            day += if now.day < wanted.day { i64::from(wanted.day - now.day) } else { i64::from(30 - now.day.min(29)) };
        }
        None
    }
}

fn numbers(text: &str) -> Option<Vec<u32>> {
    if !text.chars().all(|c| c.is_ascii_digit() || "-/. 년월일年月日".contains(c)) || !text.contains(['-', '/', '.', '월', '月']) {
        return None;
    }
    text.split(|c: char| !c.is_ascii_digit()).filter(|part| !part.is_empty()).map(|part| part.parse().ok().filter(|n| *n <= 9999)).collect()
}

fn said(lunar: Lunar, lang: i32) -> String {
    let Lunar { month, day, again } = lunar;
    let leap = if again { say(lang, ["윤", "leap ", "閏", "闰"]) } else { "" };
    match lang {
        1 => format!("lunar {leap}{month}/{day}"),
        2 => format!("旧暦 {leap}{month}月{day}日"),
        3 => format!("农历{leap}{month}月{day}日"),
        _ => format!("음력 {leap}{month}월 {day}일"),
    }
}

const WORDS: [&str; 6] = ["음력", "lunar date", "lunar", "旧暦", "农历", "陰曆"];

/// What the card shows and what is copied.
pub fn answer(text: &str, today: Day, lang: i32) -> Option<(String, String)> {
    let before = WORDS.iter().find_map(|word| text.strip_prefix(word)).map(str::trim);
    let after = WORDS.iter().find_map(|word| text.strip_suffix(word).or_else(|| text.strip_suffix("으로").and_then(|rest| rest.strip_suffix(word)))).map(|rest| rest.trim().trim_end_matches('을').trim());
    let now = ["", "오늘", "today", "今日", "今天"];
    // The day of the calendar: today, or the one named before the word.
    let solar = if before.is_some_and(|rest| now.contains(&rest)) || after.is_some_and(|rest| now.contains(&rest)) {
        Some(today)
    } else {
        after.and_then(|rest| date_named(rest, today))
    };
    let calendar = Calendar::new(lang)?;
    if let Some(day) = solar {
        let told = said(calendar.of(day.number())?, lang);
        return Some((format!("{told} · {}", long_date(day, lang)), told));
    }
    let rest = before?;
    let (rest, again) = ["윤", "leap ", "閏", "闰"].iter().find(|mark| rest.contains(*mark)).map_or((rest.to_string(), false), |mark| (rest.replace(mark, ""), true));
    let (year, month, day) = match numbers(rest.trim())?[..] {
        [year, month, day] if (1900..=2100).contains(&year) => (Some(year as i32), month, day),
        [month, day] => (None, month, day),
        _ => return None,
    };
    if !(1..=12).contains(&month) || !(1..=30).contains(&day) {
        return None;
    }
    let wanted = Lunar { month, day, again };
    let found = match year {
        // The lunar year begins between 21 January and 20 February.
        Some(year) => {
            let first = calendar.find(Lunar { month: 1, day: 1, again: false }, Day { year, month: 1, day: 20 }.number(), 40)?;
            calendar.find(wanted, first, 385).filter(|day| calendar.find(Lunar { month: 1, day: 1, again: false }, first + 1, 390).is_none_or(|next| *day < next))?
        }
        // The next one; a leap month can be nineteen years away, a thirtieth day a few.
        None => calendar.find(wanted, today.number(), if again { 40 * 366 } else { 4 * 366 })?,
    };
    let told = long_date(Day::from_number(found), lang);
    Some((format!("{told} · {}", said(wanted, lang)), told))
}

#[cfg(test)]
mod tests {
    use super::*;

    const TODAY: Day = Day { year: 2026, month: 12, day: 27 };

    fn solar(text: &str) -> Option<Day> {
        // The answer is spoken; compared by speaking the day that is expected.
        let told = answer(text, TODAY, 0)?.1;
        (0..366 * 45).map(|n| Day { year: 1985, month: 1, day: 1 }.after(n)).find(|day| long_date(*day, 0) == told)
    }

    #[test]
    fn known_days() {
        let day = |year, month, day| Some(Day { year, month, day });
        // Seollal and Chuseok as they were and will be.
        assert_eq!(solar("음력 2026년 1월 1일"), day(2026, 2, 17));
        assert_eq!(solar("음력 2025-08-15"), day(2025, 10, 6));
        assert_eq!(solar("음력 1/1"), day(2027, 2, 7));
        assert_eq!(solar("음력 8월 15일"), day(2027, 9, 15));
        assert_eq!(solar("음력 2025년 윤6월 1일"), day(2025, 7, 25));
        assert_eq!(answer("2026-02-17 음력", TODAY, 0).unwrap().1, "음력 1월 1일");
        assert_eq!(answer("2025-07-25을 음력으로", TODAY, 0).unwrap().1, "음력 윤6월 1일");
        assert!(answer("오늘 음력", TODAY, 0).is_some() && answer("음력", TODAY, 0).is_some());
        assert!(answer("农历 1月1日", TODAY, 3).is_some());
    }

    #[test]
    fn not_dates() {
        for text in ["음력 생일", "음력 13월 1일", "음력 8", "음력 2025년 윤3월 1일", "lunar eclipse", "달력"] {
            assert_eq!(answer(text, TODAY, 0), None, "{text}");
        }
    }
}
