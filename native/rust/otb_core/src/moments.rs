//! "9:30 + 2시간 15분", "오후 2시 - 45분", "9시부터 18시 30분까지": sums with the clock.

use crate::ffi::say;

/// Minutes since midnight: "9:30", "오후 2시 30분", "18시", "9시 반", "2:15 pm".
fn moment(text: &str) -> Option<i64> {
    let mut rest = text.trim();
    let mut late = None;
    for (word, half) in [("오전", false), ("오후", true), ("午前", false), ("午後", true), ("上午", false), ("下午", true)] {
        if let Some(after) = rest.strip_prefix(word) {
            (rest, late) = (after.trim(), Some(half));
        }
    }
    for (word, half) in [("am", false), ("pm", true)] {
        if let Some(before) = rest.strip_suffix(word) {
            (rest, late) = (before.trim(), Some(half));
        }
    }
    let digits = |text: &str| (!text.is_empty() && text.len() <= 2 && text.bytes().all(|b| b.is_ascii_digit())).then(|| text.parse::<i64>().ok()).flatten();
    let (hour, minute) = if let Some((hour, minute)) = rest.split_once(':') {
        (digits(hour)?, digits(minute).filter(|_| minute.len() == 2)?)
    } else if let Some((hour, minute)) = ["시", "時", "点"].iter().find_map(|word| rest.split_once(word)) {
        let minute = match minute.trim() {
            "" => 0,
            "반" | "半" => 30,
            words => digits(words.trim_end_matches(['분', '分']).trim())?,
        };
        (digits(hour.trim())?, minute)
    } else {
        // "2 pm"; a bare number is no time.
        (late.and_then(|_| digits(rest))?, 0)
    };
    if minute > 59 || hour > 24 || (hour == 24 && minute > 0) || (late.is_some() && !(1..=12).contains(&hour)) {
        return None;
    }
    Some(match late {
        Some(half) => hour % 12 + if half { 12 } else { 0 },
        None => hour,
    } * 60 + minute)
}

/// What the card shows and what is copied.
pub fn answer(text: &str, lang: i32, length: fn(&str) -> Option<f64>, spoken: fn(f64, i32) -> String) -> Option<(String, String)> {
    let range = text
        .split_once('~')
        .or_else(|| text.split_once('～'))
        .or_else(|| text.split_once("부터").map(|(from, to)| (from, to.trim().trim_end_matches("까지"))))
        .or_else(|| text.split_once("から").map(|(from, to)| (from, to.trim().trim_end_matches("まで"))))
        .or_else(|| text.split_once(" to "))
        .or_else(|| text.split_once('到'))
        .or_else(|| text.split_once('-'));
    if let Some((from, to)) = range.and_then(|(from, to)| Some((moment(from)?, moment(to)?))) {
        // Past midnight when the end is the earlier one.
        let minutes = if to > from { to - from } else { to + 1440 - from };
        let words = spoken(minutes as f64 * 60., lang);
        let hours = format!("{:.2}", minutes as f64 / 60.);
        let hours = hours.trim_end_matches('0').trim_end_matches('.');
        return Some((format!("{words} · {hours}{}", say(lang, ["시간", " h", "時間", "小时"])), words));
    }
    let (at, sign) = text.char_indices().find_map(|(at, c)| match c { '+' => Some((at, 1.)), '-' | '−' => Some((at, -1.)), _ => None })?;
    let from = moment(&text[..at])?;
    let rest = text[at..].trim_start_matches(['+', '-', '−']).trim();
    // Seconds would be lost, and a bare number could be hours.
    if rest.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let minutes = length(rest).filter(|seconds| *seconds > 0. && *seconds % 60. == 0. && *seconds <= 100. * 86400.)? / 60. * sign;
    let to = from + minutes as i64;
    let (day, clock) = (to.div_euclid(1440), to.rem_euclid(1440));
    let copy = format!("{}:{:02}", clock / 60, clock % 60);
    let shown = match day {
        0 => copy.clone(),
        1 => format!("{copy} · {}", say(lang, ["다음 날", "next day", "翌日", "次日"])),
        -1 => format!("{copy} · {}", say(lang, ["전날", "day before", "前日", "前一天"])),
        _ => format!("{copy} · {day:+}{}", say(lang, ["일", " days", "日", "天"])),
    };
    Some((shown, copy))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::answers::{length, spoken};

    fn ask(text: &str) -> Option<(String, String)> {
        answer(text, 0, length, spoken)
    }

    #[test]
    fn sums() {
        for (text, shown) in [
            ("9:30 + 2시간 15분", "11:45"),
            ("오후 2시 - 45분", "13:15"),
            ("23:00 + 90분", "0:30 · 다음 날"),
            ("0:10 - 20분", "23:50 · 전날"),
            ("9:00 + 50시간", "11:00 · +2일"),
            ("9:00~18:30", "9시간 30분 · 9.5시간"),
            ("9시부터 18시 반까지", "9시간 30분 · 9.5시간"),
            ("22:00-6:00", "8시간 · 8시간"),
            ("2 pm to 3:15 pm", "1시간 15분 · 1.25시간"),
        ] {
            assert_eq!(ask(text).map(|told| told.0).as_deref(), Some(shown), "{text}");
        }
    }

    #[test]
    fn not_times() {
        for text in ["3-4", "10 + 5", "9:30 + 2", "9:61 + 1시간", "2027-01-01", "서울부터 부산까지", "a - b", "25:00 + 1시간", "9:30 + 10초"] {
            assert_eq!(ask(text), None, "{text}");
        }
    }
}
