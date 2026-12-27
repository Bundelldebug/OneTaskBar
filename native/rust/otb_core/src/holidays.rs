//! "다음 공휴일", "다음 연휴": Korea's days off, by the same rules as the calendar's (desktop/Holidays.cpp).

use crate::dates::{long_date, Day};
use crate::ffi::say;
use crate::lunar::{Calendar, Lunar};
use std::collections::{BTreeMap, HashSet};

#[derive(Clone, Copy, PartialEq)]
enum Substitute {
    None,
    Sunday,
    Weekend,
}

/// By day number, with the days given instead of one that fell on a weekend or on another.
fn of(year: i32, calendar: &Calendar) -> BTreeMap<i64, String> {
    use Substitute::{None, Sunday, Weekend};
    let on = |month, day| Day { year, month, day }.number();
    let since = |from: i32, rule| if year >= from { rule } else { None };
    // First and last day, name, rule.
    let mut all = vec![
        (on(1, 1), on(1, 1), "신정", None),
        (on(3, 1), on(3, 1), "삼일절", since(2021, Weekend)),
        (on(5, 5), on(5, 5), "어린이날", since(2014, Weekend)),
        (on(6, 6), on(6, 6), "현충일", None),
        (on(8, 15), on(8, 15), "광복절", since(2021, Weekend)),
        (on(10, 3), on(10, 3), "개천절", since(2021, Weekend)),
        (on(12, 25), on(12, 25), "성탄절", since(2023, Weekend)),
        (on(10, 9), on(10, 9), "한글날", since(2021, Weekend)),
    ];
    if year >= 2026 {
        all.push((on(5, 1), on(5, 1), "노동절", Weekend));
        all.push((on(7, 17), on(7, 17), "제헌절", Weekend));
    }
    if year == 2026 {
        all.push((on(6, 3), on(6, 3), "전국동시지방선거", None));
    }
    for (month, day, from, most, around, name, rule) in [
        (1, 1, on(1, 1), 60, 1, "설날", since(2014, Sunday)),
        (4, 8, on(4, 1), 75, 0, "부처님오신날", since(2023, Weekend)),
        (8, 15, on(9, 1), 50, 1, "추석", since(2014, Sunday)),
    ] {
        if let Some(found) = calendar.find(Lunar { month, day, again: false }, from, most) {
            all.push((found - around, found + around, name, rule));
        }
    }
    let (mut days, mut shared) = (BTreeMap::<i64, String>::new(), HashSet::new());
    for (first, last, name, _) in &all {
        for day in *first..=*last {
            days.entry(day)
                .and_modify(|told| {
                    shared.insert(day);
                    *told += &format!(" · {name}");
                })
                .or_insert_with(|| name.to_string());
        }
    }
    let weekday = |day: i64| Day::from_number(day).weekday();
    all.sort_by_key(|holiday| holiday.1);
    let mut replaced = HashSet::new();
    for (first, last, name, rule) in all.into_iter().filter(|holiday| holiday.3 != None) {
        // The first day that is lost: to a weekend (nothing else to note), or to another holiday.
        let lost = (first..=last).find_map(|day| match weekday(day) {
            0 => Some(Option::None),
            6 => (rule == Weekend).then_some(Option::None),
            _ => shared.contains(&day).then_some(Some(day)),
        });
        let Some(overlap) = lost else { continue };
        if overlap.is_some_and(|day| !replaced.insert(day)) {
            continue;
        }
        let next = (last + 1..).find(|day| !days.contains_key(day) && !matches!(weekday(*day), 0 | 6));
        if let Some(next) = next {
            days.insert(next, format!("대체공휴일 · {name}"));
        }
    }
    days
}

fn left(days: i64, lang: i32) -> String {
    match days {
        0 => say(lang, ["오늘", "today", "今日", "今天"]).into(),
        _ => say(lang, ["{}일 뒤", "in {} days", "{} 日後", "{} 天后"]).replace("{}", &days.to_string()),
    }
}

/// What the card shows and what is copied.
pub fn answer(text: &str, today: Day, lang: i32) -> Option<(String, String)> {
    const NEXT: [&str; 9] = ["공휴일", "다음 공휴일", "휴일", "다음 휴일", "빨간 날", "korean holidays", "next korean holiday", "韓国の祝日", "韩国节假日"];
    const LONG: [&str; 5] = ["연휴", "다음 연휴", "황금연휴", "korean long weekend", "韓国の連休"];
    let long = LONG.contains(&text);
    if !long && !NEXT.contains(&text) {
        return None;
    }
    let calendar = Calendar::new(0)?;
    let mut days = of(today.year, &calendar);
    days.extend(of(today.year + 1, &calendar));
    let from = today.number();
    let words = if long {
        // Three days off or more in a row, weekends with them.
        let off = |day: i64| days.contains_key(&day) || matches!(Day::from_number(day).weekday(), 0 | 6);
        let (first, last) = days.range(from..).find_map(|(day, _)| {
            let first = (0..).map(|n| day - n).take_while(|day| off(*day)).last()?;
            let last = (0..).map(|n| day + n).take_while(|day| off(*day)).last()?;
            (last - first >= 2).then_some((first, last))
        })?;
        let mut names: Vec<&str> = days.range(first..=last).map(|(_, name)| name.as_str()).collect();
        names.dedup();
        let long = say(lang, ["{}일", "{} days", "{} 日間", "{} 天"]).replace("{}", &(last - first + 1).to_string());
        format!("{} ~ {} · {long} · {}", long_date(Day::from_number(first), lang), long_date(Day::from_number(last), lang), names[0])
    } else {
        // A festival's days are told once.
        let mut told: Vec<(&str, i64)> = Vec::new();
        for (day, name) in days.range(from..) {
            if told.last().is_none_or(|(last, _)| last != name) {
                told.push((name, *day));
            }
            if told.len() == 3 {
                break;
            }
        }
        let (name, day) = told[0];
        let after: Vec<String> = told[1..].iter().map(|(name, day)| { let day = Day::from_number(*day); format!("{name} {}/{}", day.month, day.day) }).collect();
        format!("{name} · {} · {}\n{}", long_date(Day::from_number(day), lang), left(day - from, lang), after.join(", "))
    };
    Some((words.clone(), words))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn known_years() {
        let calendar = Calendar::new(0).unwrap();
        let named = |year: i32, month, day| of(year, &calendar).get(&Day { year, month, day }.number()).cloned().unwrap_or_default();
        // As the government announced them.
        for (year, month, day, name) in [
            (2025, 1, 28, "설날"), (2025, 3, 3, "대체공휴일 · 삼일절"), (2025, 5, 5, "어린이날 · 부처님오신날"), (2025, 5, 6, "대체공휴일 · 부처님오신날"), (2025, 10, 8, "대체공휴일 · 추석"),
            (2026, 2, 17, "설날"), (2026, 3, 2, "대체공휴일 · 삼일절"), (2026, 5, 25, "대체공휴일 · 부처님오신날"), (2026, 8, 17, "대체공휴일 · 광복절"), (2026, 10, 5, "대체공휴일 · 개천절"),
            (2027, 2, 9, "대체공휴일 · 설날"), (2026, 6, 8, ""),
        ] {
            let found = named(year, month, day);
            // Which of two on one day is made up for is told either way.
            assert!(found == name || (year, month, day) == (2025, 5, 6) && found.starts_with("대체공휴일"), "{year}-{month}-{day}: {found}");
        }
    }

    #[test]
    fn next_ones() {
        let today = Day { year: 2026, month: 12, day: 27 };
        let told = answer("다음 공휴일", today, 0).unwrap().0;
        assert!(told.starts_with("신정") && told.contains("5일 뒤") && told.ends_with("설날 2/6, 대체공휴일 · 설날 2/9"), "{told}");
        // 1 January 2027 is a Friday.
        let long = answer("다음 연휴", today, 0).unwrap().0;
        assert!(long.contains("3일 · 신정"), "{long}");
        assert_eq!(answer("휴일 근무", today, 0), None);
    }
}
