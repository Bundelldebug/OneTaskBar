//! Days and clocks: the search's date questions, the calendar's summary of a day and the dock clock's tooltip.

use crate::ffi::{filled, say, string, wide, OtbText};
use windows::core::PCWSTR;
use windows::Win32::Foundation::SYSTEMTIME;
use windows::Win32::Globalization::{GetDateFormatEx, GetTimeFormatEx, DATE_LONGDATE, ENUM_DATE_FORMATS_FLAGS, TIME_NOSECONDS};
use windows::Win32::System::SystemInformation::{GetLocalTime, GetSystemTime};
use windows::Win32::System::Time::{EnumDynamicTimeZoneInformation, SystemTimeToTzSpecificLocalTimeEx, DYNAMIC_TIME_ZONE_INFORMATION};

/// A day of the Gregorian calendar.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Day {
    pub year: i32,
    pub month: u32,
    pub day: u32,
}

fn leap(year: i32) -> bool {
    year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)
}

impl Day {
    fn month_length(self) -> u32 {
        match self.month {
            1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
            4 | 6 | 9 | 11 => 30,
            2 => 28 + leap(self.year) as u32,
            _ => 0,
        }
    }

    pub fn ok(self) -> bool {
        self.day >= 1 && self.day <= self.month_length()
    }

    /// Days since 1970-01-01.
    pub fn number(self) -> i64 {
        let year = i64::from(self.year) - i64::from(self.month <= 2);
        let era = year.div_euclid(400);
        let of_era = year.rem_euclid(400);
        let of_year = (153 * ((i64::from(self.month) + 9) % 12) + 2) / 5 + i64::from(self.day) - 1;
        era * 146_097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719_468
    }

    pub fn from_number(number: i64) -> Day {
        let shifted = number + 719_468;
        let era = shifted.div_euclid(146_097);
        let of_era = shifted.rem_euclid(146_097);
        let year = (of_era - of_era / 1460 + of_era / 36_524 - of_era / 146_096) / 365;
        let of_year = of_era - (365 * year + year / 4 - year / 100);
        let month = (5 * of_year + 2) / 153;
        let day = (of_year - (153 * month + 2) / 5 + 1) as u32;
        let month = (if month < 10 { month + 3 } else { month - 9 }) as u32;
        Day { year: (year + era * 400) as i32 + (month <= 2) as i32, month, day }
    }

    pub fn after(self, days: i64) -> Day {
        Day::from_number(self.number() + days)
    }

    /// 0 Sunday to 6 Saturday.
    pub fn weekday(self) -> u32 {
        (self.number() + 4).rem_euclid(7) as u32
    }

    pub fn iso(self) -> String {
        format!("{:04}-{:02}-{:02}", self.year, self.month, self.day)
    }

    /// The ISO 8601 week: it belongs to the year its Thursday is in.
    pub fn week(self) -> i64 {
        let thursday = self.after(3 - i64::from((self.weekday() + 6) % 7));
        (thursday.number() - Day { year: thursday.year, month: 1, day: 1 }.number()) / 7 + 1
    }

    pub fn system(self) -> SYSTEMTIME {
        SYSTEMTIME { wYear: self.year as u16, wMonth: self.month as u16, wDay: self.day as u16, wDayOfWeek: self.weekday() as u16, ..Default::default() }
    }

    pub fn of(time: &SYSTEMTIME) -> Day {
        Day { year: time.wYear.into(), month: time.wMonth.into(), day: time.wDay.into() }
    }

    pub fn today() -> Day {
        Day::of(&unsafe { GetLocalTime() })
    }
}

pub fn locale(lang: i32) -> &'static str {
    say(lang, ["ko-KR", "en-US", "ja-JP", "zh-CN"])
}

/// The day written with a Windows date picture; an empty picture asks for the long date.
pub fn written(day: &SYSTEMTIME, lang: i32, picture: &str) -> String {
    let (place, picture_text) = (wide(locale(lang)), wide(picture));
    let mut out = [0u16; 128];
    unsafe {
        if picture.is_empty() {
            GetDateFormatEx(PCWSTR(place.as_ptr()), DATE_LONGDATE, Some(day), PCWSTR::null(), Some(&mut out), PCWSTR::null());
        } else {
            GetDateFormatEx(PCWSTR(place.as_ptr()), ENUM_DATE_FORMATS_FLAGS(0), Some(day), PCWSTR(picture_text.as_ptr()), Some(&mut out), PCWSTR::null());
        }
    }
    filled(&out)
}

fn clock(time: &SYSTEMTIME, lang: i32) -> String {
    let place = wide(locale(lang));
    let mut out = [0u16; 64];
    unsafe { GetTimeFormatEx(PCWSTR(place.as_ptr()), TIME_NOSECONDS, Some(time), PCWSTR::null(), Some(&mut out)) };
    filled(&out)
}

pub fn long_date(day: Day, lang: i32) -> String {
    let time = day.system();
    let (date, name) = (written(&time, lang, ""), written(&time, lang, "dddd"));
    // Some languages' long date names the weekday already.
    if date.contains(&name) {
        date
    } else {
        format!("{date} {name}")
    }
}

/// What the clocks of a Windows time zone show now.
fn there(zone: &str) -> Option<SYSTEMTIME> {
    let mut info = DYNAMIC_TIME_ZONE_INFORMATION::default();
    let mut index = 0;
    unsafe {
        while EnumDynamicTimeZoneInformation(index, &mut info) == 0 {
            index += 1;
            if !filled(&info.TimeZoneKeyName).eq_ignore_ascii_case(zone) {
                continue;
            }
            let now = GetSystemTime();
            let mut local = SYSTEMTIME::default();
            return SystemTimeToTzSpecificLocalTimeEx(Some(&info), &now, &mut local).is_ok().then_some(local);
        }
    }
    None
}

/// Windows' name of the zone and the names people ask for.
const CITIES: &[(&str, &str)] = &[
    ("Korea Standard Time", "서울|seoul|한국|korea|ソウル|首尔"),
    ("Tokyo Standard Time", "도쿄|tokyo|일본|japan|東京|东京|오사카|osaka"),
    ("China Standard Time", "베이징|beijing|상하이|shanghai|중국|china|홍콩|hong kong|北京|上海|香港"),
    ("Singapore Standard Time", "싱가포르|singapore|シンガポール|新加坡|쿠알라룸푸르|kuala lumpur|마닐라|manila"),
    ("SE Asia Standard Time", "방콕|bangkok|하노이|hanoi|호찌민|자카르타|jakarta|태국|thailand|베트남|vietnam"),
    ("India Standard Time", "뉴델리|new delhi|인도|india|뭄바이|mumbai"),
    ("Arabian Standard Time", "두바이|dubai|ドバイ|迪拜"),
    ("Russian Standard Time", "모스크바|moscow|モスクワ|莫斯科"),
    ("GMT Standard Time", "런던|london|영국|uk|ロンドン|伦敦"),
    ("Romance Standard Time", "파리|paris|프랑스|france|마드리드|madrid|パリ|巴黎"),
    ("W. Europe Standard Time", "베를린|berlin|독일|germany|로마|rome|암스테르담|amsterdam|ベルリン|柏林"),
    ("Eastern Standard Time", "뉴욕|new york|워싱턴|washington|보스턴|boston|토론토|toronto|ニューヨーク|纽约"),
    ("Central Standard Time", "시카고|chicago|댈러스|dallas|シカゴ|芝加哥"),
    ("Mountain Standard Time", "덴버|denver"),
    ("Pacific Standard Time", "로스앤젤레스|los angeles|la|샌프란시스코|san francisco|시애틀|seattle|밴쿠버|vancouver|ロサンゼルス|洛杉矶"),
    ("Hawaiian Standard Time", "하와이|hawaii|호놀룰루|honolulu|ハワイ|夏威夷"),
    ("AUS Eastern Standard Time", "시드니|sydney|멜버른|melbourne|シドニー|悉尼"),
    ("UTC", "utc|gmt|협정 세계시"),
];

/// What the card shows and what Enter copies.
type Told = (String, String);

fn city_time(name: &str, lang: i32) -> Option<Told> {
    let zone = CITIES.iter().find(|(_, words)| words.split('|').any(|word| word == name))?.0;
    let time = there(zone)?;
    let shown = clock(&time, lang);
    let date = written(&time, lang, say(lang, ["M월 d일 ddd", "ddd, MMM d", "M月d日 (ddd)", "M月d日 ddd"]));
    Some((format!("{shown} · {date}"), shown))
}

/// "2027-01-01", "2027년 1월 1일", "12월 25일", "12/25", "christmas"; a day without its year is the next one.
pub fn date_named(text: &str, today: Day) -> Option<Day> {
    let words = match text {
        "크리스마스" | "성탄절" | "christmas" | "クリスマス" | "圣诞节" => "12-25",
        "새해" | "new year" | "元旦" | "正月" => "1-1",
        other => other,
    };
    if !words.chars().all(|c| c.is_ascii_digit() || "-/. 년월일年月日".contains(c)) || !words.contains(['-', '/', '.', '월', '月']) {
        return None; // "25일" alone is not a date
    }
    let numbers: Vec<u32> = words
        .split(|c: char| !c.is_ascii_digit())
        .filter(|part| !part.is_empty())
        .map(|part| part.parse().ok().filter(|n| *n <= 9999))
        .collect::<Option<_>>()?;
    match numbers[..] {
        [year, month, day] => Some(Day { year: year as i32, month, day }).filter(|d| year >= 1700 && d.ok()),
        // 29 February can be years away.
        [month, day] => (0..9).map(|later| Day { year: today.year + later, month, day }).find(|d| d.ok() && d.number() >= today.number()),
        _ => None,
    }
}

fn tidy(text: &str) -> &str {
    text.trim_start_matches([' ', '\t']).trim_end_matches([' ', '\t', '?'])
}

fn without_start<'a>(text: &'a str, words: &[&str]) -> Option<&'a str> {
    words.iter().find_map(|word| text.strip_prefix(word)).map(tidy).filter(|rest| !rest.is_empty())
}

fn without_end<'a>(text: &'a str, words: &[&str]) -> Option<&'a str> {
    words.iter().find_map(|word| text.strip_suffix(word)).map(tidy).filter(|rest| !rest.is_empty())
}

fn count(text: &str) -> Option<i64> {
    (text.len() <= 5 && text.chars().all(|c| c.is_ascii_digit())).then(|| text.parse().ok()).flatten()
}

/// Dates and times asked in the search, in small letters: "도쿄 시간", "time in london", "12월 31일까지", "100일 후".
pub fn answer(text: &str, today: Day, lang: i32) -> Option<Told> {
    let city = without_start(text, &["time in "])
        .or_else(|| without_end(text, &[" 현재 시간", " 시간", " 시각", " 몇 시", " 몇시", " time", "の時間", " 時間", " 时间", "时间"]));
    if let Some(told) = city.and_then(|name| city_time(name, lang)) {
        return Some(told);
    }
    let until = without_start(text, &["until ", "days until ", "days to "]).or_else(|| without_end(text, &["까지 며칠", "까지", "まで"]));
    if let Some(named) = until {
        let target = date_named(named, today)?;
        let left = target.number() - today.number();
        let number = left.abs().to_string();
        let words = match left {
            0 => say(lang, ["오늘", "Today", "今日", "今天"]).to_string(),
            1.. => format!("{}{number}{}", say(lang, ["", "", "あと ", "还有 "]), say(lang, ["일 남음", " days left", " 日", " 天"])),
            _ => format!("{number}{}", say(lang, ["일 지남", " days ago", " 日前", " 天前"])),
        };
        return Some((format!("{words} · {}", long_date(target, lang)), number));
    }
    let ahead = without_end(text, &["일 후", "일 뒤", "일후", "일뒤", " days later", " days from now", "日後", "天后"])
        .or_else(|| without_start(text, &["in "]).and_then(|rest| without_end(rest, &[" days"])))
        .and_then(count);
    let back = without_end(text, &["일 전", "일전", " days ago", "日前", "天前"]).and_then(count);
    let day = long_date(today.after(ahead.or(back.map(|days| -days))?), lang);
    Some((day.clone(), day))
}

/// How far a day is from today, or this week's number on today itself.
pub fn summary(day: Day, today: Day, lang: i32) -> String {
    let away = day.number() - today.number();
    let number = away.abs();
    match away {
        0 => format!("{}{}{}", say(lang, ["", "Week ", "第", "第"]), day.week(), say(lang, ["주차", "", "週", "周"])),
        1 => say(lang, ["내일", "Tomorrow", "明日", "明天"]).into(),
        -1 => say(lang, ["어제", "Yesterday", "昨日", "昨天"]).into(),
        2.. => format!("{}{number}{}", say(lang, ["", "In ", "", ""]), say(lang, ["일 후", " days", "日後", "天后"])),
        _ => format!("{number}{}", say(lang, ["일 전", " days ago", "日前", "天前"])),
    }
}

#[repr(C)]
pub struct OtbDay {
    pub year: i32,
    pub month: i32,
    pub day: i32,
}

impl From<OtbDay> for Day {
    fn from(day: OtbDay) -> Day {
        Day { year: day.year, month: day.month as u32, day: day.day as u32 }
    }
}

#[no_mangle]
pub extern "C" fn otb_day_summary(day: OtbDay, today: OtbDay, lang: i32) -> OtbText {
    let (day, today): (Day, Day) = (day.into(), today.into());
    if day.ok() && today.ok() {
        summary(day, today, lang).into()
    } else {
        OtbText::EMPTY
    }
}

/// The day so many days on, within the calendar's 1900 to 2119; the same day past either end.
#[no_mangle]
pub extern "C" fn otb_day_walk(day: OtbDay, days: i32) -> OtbDay {
    let from: Day = day.into();
    let to = if from.ok() { from.after(days.into()) } else { from };
    let kept = if (1900..=2119).contains(&to.year) { to } else { from };
    OtbDay { year: kept.year, month: kept.month as i32, day: kept.day as i32 }
}

/// Move by whole months, optionally selecting the first (-1) or last (+1) day.
#[no_mangle]
pub extern "C" fn otb_day_page(day: OtbDay, months: i32, edge: i32) -> OtbDay {
    let from = Day { year: day.year, month: day.month as u32, day: day.day as u32 };
    if !from.ok() || !(1900..=2119).contains(&from.year) || !(-12..=12).contains(&months) {
        return day;
    }
    let index = day.month - 1 + months;
    let year = day.year + index.div_euclid(12);
    if !(1900..=2119).contains(&year) {
        return day;
    }
    let month = index.rem_euclid(12) + 1;
    let last = Day { year, month: month as u32, day: 1 }.month_length() as i32;
    let chosen = match edge {
        -1 => 1,
        1 => last,
        _ => day.day.min(last),
    };
    OtbDay { year, month, day: chosen }
}

#[no_mangle]
pub extern "C" fn otb_day_week_edge(day: OtbDay, end: i32) -> OtbDay {
    let from = Day { year: day.year, month: day.month as u32, day: day.day as u32 };
    if !from.ok() {
        return day;
    }
    let target = if end == 0 { 0 } else { 6 };
    otb_day_walk(day, target - from.weekday() as i32)
}

/// The dock clock's tooltip: today in full, and on a second line the time in a chosen city (`name` as it is shown).
///
/// # Safety
/// The pointers hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_clock_words(zone: *const u16, zone_len: usize, name: *const u16, name_len: usize, lang: i32) -> OtbText {
    let today = Day::today();
    let mut words = long_date(today, lang);
    if let Some(time) = there(&string(zone, zone_len)) {
        words += &format!("\n{} {}", string(name, name_len), clock(&time, lang));
        // Another day there is said by its date.
        if Day::of(&time) != today {
            words += &format!(" · {}", written(&time, lang, say(lang, ["M월 d일", "MMM d", "M月d日", "M月d日"])));
        }
    }
    words.into()
}

#[cfg(test)]
mod tests {
    use super::*;

    const TODAY: Day = Day { year: 2026, month: 12, day: 25 };

    #[test]
    fn calendar_navigation() {
        let date = |year, month, day| OtbDay { year, month, day };
        let key = |d: OtbDay| (d.year, d.month, d.day);
        assert_eq!(key(otb_day_page(date(2028, 1, 31), 1, 0)), (2028, 2, 29));
        assert_eq!(key(otb_day_page(date(2028, 2, 29), -12, 0)), (2027, 2, 28));
        assert_eq!(key(otb_day_page(date(2027, 1, 15), -1, 0)), (2026, 12, 15));
        assert_eq!(key(otb_day_page(date(2027, 2, 15), 0, 1)), (2027, 2, 28));
        assert_eq!(key(otb_day_page(date(2027, 2, 15), 0, -1)), (2027, 2, 1));
        assert_eq!(key(otb_day_week_edge(date(2027, 1, 1), 0)), (2026, 12, 27));
        assert_eq!(key(otb_day_week_edge(date(2027, 1, 1), 1)), (2027, 1, 2));
        assert_eq!(key(otb_day_page(date(1900, 1, 1), -1, 0)), (1900, 1, 1));
        assert_eq!(key(otb_day_page(date(2119, 12, 31), 12, 0)), (2119, 12, 31));
    }

    #[test]
    fn days_and_numbers_agree() {
        assert_eq!(Day { year: 1970, month: 1, day: 1 }.number(), 0);
        for number in (-100_000..100_000).step_by(37) {
            let day = Day::from_number(number);
            assert!(day.ok());
            assert_eq!(day.number(), number);
        }
        assert_eq!(TODAY.weekday(), 5);
        assert_eq!(TODAY.after(7).iso(), "2027-01-01");
        assert!(!Day { year: 2100, month: 2, day: 29 }.ok());
    }

    #[test]
    fn iso_weeks() {
        for (year, month, day, week) in [(2026, 12, 25, 52), (2027, 1, 1, 53), (2027, 1, 4, 1), (2024, 12, 30, 1), (2021, 1, 3, 53)] {
            assert_eq!(Day { year, month, day }.week(), week, "{year}-{month}-{day}");
        }
    }

    #[test]
    fn dates_asked() {
        for (asked, wanted) in [
            ("2027-01-01까지", "7"), ("12월 31일까지", "6"), ("until 12/24", "364"), ("크리스마스까지", "0"), ("2026년 12월 20일까지", "5"),
        ] {
            assert_eq!(answer(asked, TODAY, 0).map(|told| told.1).as_deref(), Some(wanted), "{asked}");
        }
        for (asked, wanted) in [("2월 29일까지", "2028"), ("7일 후", "2027"), ("100일 전", "2026"), ("in 7 days", "2027"), ("도쿄 시간", ":"), ("time in new york", ":")] {
            assert!(answer(asked, TODAY, 0).is_some_and(|told| told.0.contains(wanted)), "{asked}");
        }
        for asked in ["화면 시간", "2026-13-40까지", "25일까지", "끝까지", "며칠 전", "", "까지"] {
            assert_eq!(answer(asked, TODAY, 0), None, "{asked}");
        }
    }

    #[test]
    fn summaries() {
        assert_eq!(summary(TODAY, TODAY, 0), "52주차");
        assert_eq!(summary(TODAY.after(1), TODAY, 0), "내일");
        assert_eq!(summary(TODAY.after(7), TODAY, 0), "7일 후");
        assert_eq!(summary(TODAY.after(-3), TODAY, 1), "3 days ago");
    }
}
