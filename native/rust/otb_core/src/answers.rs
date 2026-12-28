//! "Answers in the search": a question that is a sum, a conversion, a date, a timer or something this PC can do at once
//! gets a card above the results.

use crate::dates::{self, Day};
use crate::ffi::{say, string, OtbText};
use crate::{chance, close_app, heavy, holidays, layouts, lunar, moments, money, ping, ports, power_plan, qr, room, sites, texts, wifi_share};
use windows::Win32::NetworkManagement::IpHelper::{
    GetAdaptersAddresses, GAA_FLAG_INCLUDE_GATEWAYS, GAA_FLAG_SKIP_ANYCAST, GAA_FLAG_SKIP_DNS_SERVER, GAA_FLAG_SKIP_MULTICAST, IP_ADAPTER_ADDRESSES_LH,
};
use windows::Win32::NetworkManagement::Ndis::IfOperStatusUp;
use windows::Win32::Networking::WinSock::{AF_INET, SOCKADDR_IN};
use windows::Win32::Security::Cryptography::{BCryptGenRandom, BCRYPT_USE_SYSTEM_PREFERRED_RNG};

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
#[repr(i32)]
pub enum Kind {
    #[default]
    None,
    Sum,
    Timer,
    Focus,
    Pc,
    Date,
    Reminder,
    Colour,
    Password,
    Address,
    Qr,
    /// `seconds` from now, `task` a power_plan::Act; 0 seconds call it off.
    Power,
    /// `copy` is the page.
    Web,
    Chance,
    /// `conversion` while the rates are on their way; `value` 0 without them.
    Money,
    /// `task` a layouts::Task, `copy` its name; the C++ side asks layouts for the words.
    Layout,
    /// `task` a snippets::Task, `copy` its text, `due` its name.
    Snippet,
    Port,
    /// Made of the typed text; `copy` is all of it.
    Text,
    /// `conversion` while it is measured.
    Heavy,
    /// Something about this PC, to read.
    State,
    /// An app to close; its program in `copy`.
    Close,
    /// How fast a host answers; a conversion while that is awaited.
    Ping,
}

/// What Enter does and the card shows. `copy` is what is copied (the reminder's title, the QR code's text).
#[derive(Default, Debug)]
pub struct Answer {
    pub kind: Kind,
    pub conversion: bool,
    pub task: i32,
    pub value: f64,
    pub seconds: f64,
    pub colour: i32,
    pub copy: String,
    pub due: String,
    pub words: String,
}

/// One small letter for each letter, so that places in the text stay the same.
pub fn lower(text: &str) -> String {
    text.chars()
        .map(|c| {
            let mut small = c.to_lowercase();
            match (small.next(), small.next()) {
                (Some(one), None) => one,
                _ => c,
            }
        })
        .collect()
}

fn tidy(text: &str) -> &str {
    text.trim_matches([' ', '\t'])
}

// ---- sums ----

/// A small calculator: + - * / ^, brackets, unary minus, postfix % (a hundredth; after + or - a share of the left side,
/// as a pocket calculator does: 240 + 10% = 264). Each part answers its value and whether it was a bare percentage.
struct Calc<'a> {
    text: &'a [u8],
    at: usize,
    depth: usize,
}

impl Calc<'_> {
    fn run(text: &str) -> Option<f64> {
        let mut calc = Calc { text: text.as_bytes(), at: 0, depth: 0 };
        let value = calc.sum()?.0;
        (calc.peek().is_none() && value.is_finite()).then_some(value)
    }

    fn peek(&mut self) -> Option<u8> {
        while self.text.get(self.at) == Some(&b' ') {
            self.at += 1;
        }
        self.text.get(self.at).copied()
    }

    fn eat(&mut self, wanted: u8) -> bool {
        let there = self.peek() == Some(wanted);
        self.at += there as usize;
        there
    }

    fn sum(&mut self) -> Option<(f64, bool)> {
        self.depth += 1;
        if self.depth > 60 {
            return None;
        }
        let (mut value, mut percent) = self.product()?;
        while let Some(sign @ (b'+' | b'-')) = self.peek() {
            self.at += 1;
            let (right, share) = self.product()?;
            let change = if share { value * right } else { right };
            value += if sign == b'+' { change } else { -change };
            percent = false;
        }
        self.depth -= 1;
        Some((value, percent))
    }

    fn product(&mut self) -> Option<(f64, bool)> {
        let (mut value, mut percent) = self.power()?;
        while let Some(sign @ (b'*' | b'/')) = self.peek() {
            self.at += 1;
            let right = self.power()?.0;
            if sign == b'/' && right == 0. {
                return None;
            }
            value = if sign == b'/' { value / right } else { value * right };
            percent = false;
        }
        Some((value, percent))
    }

    fn power(&mut self) -> Option<(f64, bool)> {
        let (base, percent) = self.signed()?;
        if !self.eat(b'^') {
            return Some((base, percent));
        }
        self.depth += 1;
        if self.depth > 60 {
            return None;
        }
        let raised = base.powf(self.power()?.0);
        self.depth -= 1;
        Some((raised, false))
    }

    fn signed(&mut self) -> Option<(f64, bool)> {
        let mut negative = false;
        while let Some(sign @ (b'+' | b'-')) = self.peek() {
            self.at += 1;
            negative ^= sign == b'-';
        }
        let mut value = self.plain()?;
        let percent = self.eat(b'%');
        if percent {
            value /= 100.;
        }
        Some((if negative { -value } else { value }, percent))
    }

    fn plain(&mut self) -> Option<f64> {
        if self.eat(b'(') {
            let value = self.sum()?.0;
            return self.eat(b')').then_some(value);
        }
        self.peek();
        let from = self.at;
        while self.text.get(self.at).is_some_and(|c| c.is_ascii_digit() || *c == b'.') {
            self.at += 1;
        }
        core::str::from_utf8(&self.text[from..self.at]).ok()?.parse().ok()
    }
}

/// The sum in the calculator's own symbols: × x ÷ become * /, thousands commas go, "a% of b" and "b의 a%" become a% * b.
/// None when the words are not a sum.
fn normalized(text: &str) -> Option<String> {
    let letters: Vec<char> = text.chars().collect();
    let digit = |i: usize| letters.get(i).is_some_and(char::is_ascii_digit);
    let mut out = String::new();
    for (i, &c) in letters.iter().enumerate() {
        out.push(match c {
            '×' | '·' => '*',
            '÷' => '/',
            // "3 x 4" or "3x4": between numbers only.
            'x' => {
                let before = letters[..i].iter().rev().find(|c| **c != ' ');
                let after = letters[i + 1..].iter().find(|c| **c != ' ');
                let between = before.is_some_and(|c| c.is_ascii_digit() || matches!(c, ')' | '%')) && after.is_some_and(|c| c.is_ascii_digit() || matches!(c, '(' | '.'));
                if between { '*' } else { 'x' }
            }
            ',' if i > 0 && digit(i - 1) && digit(i + 1) => continue, // 1,200
            other => other,
        });
    }
    if let Some((share, whole)) = out.split_once("% of ") {
        out = format!("{share}%*({whole})");
    }
    if let Some((whole, share)) = out.split_once('의') {
        let share = tidy(share);
        if share.ends_with('%') {
            out = format!("({whole})*{share}");
        }
    }
    out.retain(|c| c != '=');
    let sum = tidy(&out);
    // An operator after its first number: a bare "-5" or "42" is not a question to answer.
    let first = sum.find(|c: char| c.is_ascii_digit())?;
    (sum.chars().all(|c| c.is_ascii_digit() || ". +-*/^%()".contains(c)) && sum[first..].contains(['+', '-', '*', '/', '^', '%'])).then(|| sum.to_string())
}

/// `digits` significant digits, without zeros at the end.
fn significant(value: f64, digits: usize) -> String {
    let science = format!("{:.*e}", digits - 1, value);
    let Some((mantissa, exponent)) = science.split_once('e') else { return science };
    let power: i32 = exponent.parse().unwrap_or(0);
    let short = |text: &str| if text.contains('.') { text.trim_end_matches('0').trim_end_matches('.').to_string() } else { text.to_string() };
    if power < -4 || power >= digits as i32 {
        return format!("{}e{}{:02}", short(mantissa), if power < 0 { '-' } else { '+' }, power.abs());
    }
    short(&format!("{:.*}", (digits as i32 - 1 - power).max(0) as usize, value))
}

/// The number as the card shows it: up to 10 significant digits, grouped thousands, no trailing zeros.
pub fn number(value: f64) -> String {
    let text = significant(if value.abs() < 1e-12 { 0. } else { value }, 10);
    if text.contains('e') || !value.is_finite() {
        return text;
    }
    let (sign, rest) = text.strip_prefix('-').map_or(("", text.as_str()), |rest| ("-", rest));
    let (whole, part) = rest.split_once('.').map_or((rest, String::new()), |(whole, part)| (whole, format!(".{part}")));
    let mut grouped = String::new();
    for (i, c) in whole.chars().enumerate() {
        if i > 0 && (whole.len() - i) % 3 == 0 {
            grouped.push(',');
        }
        grouped.push(c);
    }
    format!("{sign}{grouped}{part}")
}

// ---- lengths of time ----

/// "1시간 30분", "90s", "10 min", "5": in seconds (a bare number is minutes).
pub fn length(words: &str) -> Option<f64> {
    let mut rest = words.trim_start_matches(' ');
    let mut total = None;
    while !rest.is_empty() {
        let digits = rest.find(|c: char| !c.is_ascii_digit() && c != '.').unwrap_or(rest.len());
        let amount: f64 = rest[..digits].parse().ok()?;
        rest = rest[digits..].trim_start_matches(' ');
        let end = rest.find(|c: char| c.is_ascii_digit() || c == ' ').unwrap_or(rest.len());
        let scale = match &rest[..end] {
            "" | "분" | "m" | "min" | "mins" | "minute" | "minutes" => 60.,
            "시간" | "h" | "hr" | "hrs" | "hour" | "hours" => 3600.,
            "초" | "s" | "sec" | "secs" | "second" | "seconds" => 1.,
            _ => return None,
        };
        total = Some(total.unwrap_or(0.) + amount * scale);
        rest = rest[end..].trim_start_matches(' ');
    }
    total
}

pub fn spoken(seconds: f64, lang: i32) -> String {
    let s = (seconds + 0.5) as i64;
    let mut out = String::new();
    for (amount, unit) in [(s / 3600, ["시간 ", " h ", "時間 ", "小时 "]), (s % 3600 / 60, ["분 ", " min ", "分 ", "分钟 "])] {
        if amount > 0 {
            out += &format!("{amount}{}", say(lang, unit));
        }
    }
    if s % 60 > 0 || out.is_empty() {
        out += &format!("{}{}", s % 60, say(lang, ["초 ", " s ", "秒 ", "秒 "]));
    }
    tidy(&out).to_string()
}

fn session(text: &str, lang: i32) -> Option<Answer> {
    let around = |words: [&str; 2]| words.iter().find_map(|word| text.strip_prefix(word).or_else(|| text.strip_suffix(word))).map(tidy);
    let (kind, seconds, most, before, after) = if let Some(rest) = around(["집중", "focus"]) {
        let seconds = if rest.is_empty() { Some(1500.) } else { length(rest) };
        (Kind::Focus, seconds, 12., ["", "Start focus: ", "", ""], [" 집중 시작", "", "の集中を開始", "专注开始"])
    } else {
        let rest = around(["타이머", "timer"])?;
        (Kind::Timer, length(rest), 24., ["", "Start timer: ", "", ""], [" 타이머 시작", "", "のタイマーを開始", "计时器开始"])
    };
    // The keyword was there: whatever else the words are, they are not another kind of question.
    let Some(seconds) = seconds.filter(|s| *s > 0. && *s <= most * 3600.) else { return Some(Answer::default()) };
    Some(Answer { kind, seconds, words: format!("{}{}{}", say(lang, before), spoken(seconds, lang), say(lang, after)), ..Default::default() })
}

// ---- units ----

#[derive(Clone, Copy, PartialEq)]
enum Measure {
    Length,
    Mass,
    Heat,
    Area,
    Volume,
    Speed,
    Data,
}

struct Unit {
    words: &'static str, // the first one is shown
    measure: Measure,
    scale: f64,          // in the measure's base unit
    other: &'static str, // what it becomes when no unit is asked for; empty: only on request (also a common word)
}

const fn unit(words: &'static str, measure: Measure, scale: f64, other: &'static str) -> Unit {
    Unit { words, measure, scale, other }
}

const UNITS: &[Unit] = &[
    unit("km 킬로미터 킬로 kilometer kilometers kilometre kilometres", Measure::Length, 1000., "mi"),
    unit("mi 마일 mile miles", Measure::Length, 1609.344, "km"),
    unit("cm 센티미터 센티 centimeter centimeters centimetre centimetres", Measure::Length, 0.01, "in"),
    unit("mm 밀리미터 밀리 millimeter millimeters", Measure::Length, 0.001, "in"),
    unit("in 인치 inch inches \"", Measure::Length, 0.0254, "cm"),
    unit("ft 피트 foot feet", Measure::Length, 0.3048, "m"),
    unit("yd 야드 yard yards", Measure::Length, 0.9144, "m"),
    unit("m 미터 meter meters metre metres", Measure::Length, 1., ""),
    unit("kg 킬로그램 kilogram kilograms", Measure::Mass, 1000., "lb"),
    unit("lb 파운드 lbs pound pounds", Measure::Mass, 453.59237, "kg"),
    unit("oz 온스 ounce ounces", Measure::Mass, 28.349523125, "g"),
    unit("g 그램 gram grams", Measure::Mass, 1., ""),
    unit("°c 섭씨 ℃ celsius c", Measure::Heat, 1., "°f"),
    unit("°f 화씨 ℉ fahrenheit f", Measure::Heat, 1., "°c"),
    unit("m² 제곱미터 m2 sqm 평방미터", Measure::Area, 1., "평"),
    unit("평 pyeong", Measure::Area, 400. / 121., "m²"),
    unit("ft² ft2 sqft 제곱피트", Measure::Area, 0.09290304, "m²"),
    unit("l 리터 liter liters litre litres", Measure::Volume, 1., ""),
    unit("ml 밀리리터 milliliter milliliters", Measure::Volume, 0.001, ""),
    unit("gal 갤런 gallon gallons", Measure::Volume, 3.785411784, "l"),
    unit("km/h kmh kph 킬로미터/시", Measure::Speed, 1., "mph"),
    unit("mph 마일/시", Measure::Speed, 1.609344, "km/h"),
    unit("m/s 초속", Measure::Speed, 3.6, "km/h"),
    unit("b byte bytes 바이트", Measure::Data, 1., ""),
    unit("kb 킬로바이트", Measure::Data, 1024., ""),
    unit("mb 메가 메가바이트", Measure::Data, 1048576., ""),
    unit("gb 기가 기가바이트", Measure::Data, 1073741824., ""),
    unit("tb 테라 테라바이트", Measure::Data, 1099511627776., ""),
];

fn unit_named(name: &str) -> Option<&'static Unit> {
    UNITS.iter().find(|unit| unit.words.split(' ').any(|word| word == name))
}

fn shown(unit: &Unit) -> String {
    let name = unit.words.split(' ').next().unwrap_or_default();
    match name {
        "°c" => "°C".into(),
        "°f" => "°F".into(),
        "l" => "L".into(),
        _ if unit.measure == Measure::Data => name.to_uppercase(),
        _ => name.into(),
    }
}

fn convert(text: &str) -> Option<Answer> {
    let unsigned = text.strip_prefix(['-', '+']).unwrap_or(text);
    let digits = unsigned.find(|c: char| !c.is_ascii_digit() && c != '.' && c != ',')?;
    if !unsigned[..digits].ends_with(|c: char| c.is_ascii_digit()) {
        return None;
    }
    let mut value: f64 = unsigned[..digits].replace(',', "").parse().ok()?;
    if text.starts_with('-') {
        value = -value;
    }
    let words = tidy(&unsigned[digits..]);
    // A name of its own first: "in" is a unit and a word between two units.
    let (from, to) = if unit_named(words).is_some() {
        (words, "")
    } else {
        let (from, to) = [" to ", " in ", " as ", "->", "=", "를 ", "을 ", "는 ", "은 ", " "].iter().find_map(|word| words.split_once(word))?;
        // "인치로", "센티미터는", "몇 평"
        let to = tidy(to);
        let to = to.strip_prefix("몇 ").map_or(to, tidy);
        let bare = ["으로", "로", "는", "은", "?"].iter().find_map(|tail| to.strip_suffix(tail)).map_or(to, tidy);
        (tidy(from), if unit_named(to).is_some() { to } else { bare })
    };
    let a = unit_named(from)?;
    // "5g", "20c" alone are other questions too.
    if to.is_empty() && (a.other.is_empty() || from == "c" || from == "f") {
        return None;
    }
    let b = unit_named(if to.is_empty() { a.other } else { to })?;
    if b.words == a.words || b.measure != a.measure {
        return None;
    }
    value = match a.measure {
        Measure::Heat if a.words.starts_with("°c") => value * 9. / 5. + 32.,
        Measure::Heat => (value - 32.) * 5. / 9.,
        _ if value < 0. => return None,
        _ => value * a.scale / b.scale,
    };
    // Six figures are enough to read; a whole number keeps all of its own.
    if (value - value.round()).abs() > 1e-9 * value.abs().max(1.) {
        value = significant(value, 6).parse().ok()?;
    }
    value.is_finite().then(|| Answer { kind: Kind::Sum, conversion: true, value, words: format!("= {} {}", number(value), shown(b)), ..Default::default() })
}

// ---- the rest ----

/// "할 일 우유 사기", "리마인더 내일 회의", "todo tomorrow buy milk": the title as it was typed.
fn reminder(query: &str, today: Day) -> Option<Answer> {
    // As many letters off the text as typed as the small-letter word has.
    fn off<'a>(said: &'a str, words: &[&str]) -> Option<(&'a str, usize)> {
        let small = lower(said);
        let index = words.iter().position(|word| small.starts_with(word))?;
        let (at, _) = said.char_indices().nth(words[index].chars().count())?;
        Some((tidy(&said[at..]), index))
    }
    let (title, _) = off(tidy(query), &["할 일 ", "할일 ", "리마인더 ", "remind me to ", "reminder ", "todo ", "to do ", "リマインダー ", "提醒 "])?;
    const DAYS: [&str; 9] = ["오늘 ", "내일 ", "모레 ", "today ", "tomorrow ", "今日 ", "明日 ", "今天 ", "明天 "];
    let (title, due) = match off(title, &DAYS) {
        Some((rest, index)) => (rest, today.after([0, 1, 2, 0, 1, 0, 1, 0, 1][index]).iso()),
        None => (title, String::new()),
    };
    if title.is_empty() {
        return None;
    }
    let words = if due.is_empty() { title.to_string() } else { format!("{title} · {}", &due[5..]) };
    Some(Answer { kind: Kind::Reminder, copy: title.into(), due, words, ..Default::default() })
}

/// A time of day somewhere in the text: "오후 3시", "15:30", "3pm", "午後3時".
fn clock_word(word: &str, before: &str, after: &str) -> bool {
    let word = word.strip_suffix(['에', 'に']).unwrap_or(word);
    if matches!(word, "정오" | "자정" | "noon" | "midnight" | "正午" | "午夜") {
        return true;
    }
    let markers = ["오전", "오후", "午前", "午後", "上午", "下午"];
    let body = markers.iter().find_map(|m| word.strip_prefix(m)).unwrap_or(word);
    let split = body.bytes().take_while(u8::is_ascii_digit).count();
    if !(1..=2).contains(&split) {
        return false;
    }
    let hour = body[..split].parse::<u32>().unwrap_or(99);
    let tail = &body[split..];
    let am_pm = |s: &str| matches!(s, "am" | "pm" | "a.m." | "p.m.");
    let minutes = |s: &str| {
        (1..=2).contains(&s.len()) && s.bytes().all(|b| b.is_ascii_digit()) && s.parse::<u32>().is_ok_and(|n| n < 60)
    };
    let suffix = if let Some(rest) = tail.strip_prefix(':') {
        if !rest.get(..2).is_some_and(minutes) {
            return false;
        }
        &rest[2..]
    } else if let Some(rest) = tail.strip_prefix(['시', '時', '点', '點']) {
        if !matches!(rest, "" | "반" | "半") && !rest.strip_suffix(['분', '分']).is_some_and(minutes) {
            return false;
        }
        if let Some(m) = after.strip_suffix(['분', '分']) {
            if m.starts_with(|c: char| c.is_ascii_digit()) && !minutes(m) {
                return false;
            }
        }
        ""
    } else if am_pm(tail) || (tail.is_empty() && am_pm(after)) {
        tail
    } else {
        return false;
    };
    if !suffix.is_empty() && !am_pm(suffix) {
        return false;
    }
    if am_pm(suffix) || am_pm(after) || body != word || markers.contains(&before) {
        (1..=12).contains(&hour)
    } else {
        hour < 24
    }
}

/// "내일 오후 3시 치과", "금요일 10시 회의", "12월 28일 7시 저녁 약속", "tomorrow 3pm dentist": a day, a time and something to
/// do make an entry without being called one. The time stays in the title: what is due has a day only.
fn noted(query: &str, today: Day) -> Option<Answer> {
    const DAYS: [(&str, i64); 14] = [
        ("오늘", 0), ("내일", 1), ("모레", 2), ("글피", 3), ("today", 0), ("tonight", 0), ("tomorrow", 1), ("今日", 0), ("明日", 1), ("明後日", 2), ("今天", 0), ("明天", 1), ("后天", 2), ("後天", 2),
    ];
    const WEEK: [[&str; 4]; 7] = [
        ["일요일", "sunday", "日曜日", "星期日"], ["월요일", "monday", "月曜日", "星期一"], ["화요일", "tuesday", "火曜日", "星期二"], ["수요일", "wednesday", "水曜日", "星期三"], ["목요일", "thursday", "木曜日", "星期四"],
        ["금요일", "friday", "金曜日", "星期五"], ["토요일", "saturday", "土曜日", "星期六"],
    ];
    let words: Vec<&str> = tidy(query).split_whitespace().collect();
    if words.len() < 3 {
        return None;
    }
    let folded: Vec<_> = words.iter().map(|w| lower(w)).collect();
    let clock = folded.iter().enumerate().position(|(i, word)| {
        let before = if i == 0 { "" } else { folded[i - 1].as_str() };
        clock_word(word, before, folded.get(i + 1).map_or("", String::as_str))
    })?;
    // Longest date first, including dates within the title.
    let named = |part: &[String]| -> Option<Day> {
        let text = part.join(" ");
        let text = text.strip_prefix("on ").unwrap_or(&text);
        if let Some((_, after)) = DAYS.iter().find(|(word, _)| *word == text) {
            return Some(today.after(*after));
        }
        if let Some(name) = text.strip_prefix("다음 주 ").or_else(|| text.strip_prefix("다음주 ")) {
            let at = WEEK.iter().position(|names| names.contains(&name))?;
            let monday = (today.weekday() + 6) % 7;
            return Some(today.after(7 - monday as i64 + ((at + 6) % 7) as i64));
        }
        if let Some(at) = WEEK.iter().position(|names| names.contains(&text)) {
            // Today's own name means the one a week from now.
            let ahead = (at as i64 - i64::from(today.weekday()) + 6).rem_euclid(7) + 1;
            return Some(today.after(ahead));
        }
        dates::date_named(text, today).filter(|day| day.number() >= today.number())
    };
    let (start, end, day) = (1..=3.min(words.len() - 1)).rev().find_map(|len| {
        (0..=words.len() - len).find_map(|start| {
            let end = start + len;
            if (start..end).contains(&clock) {
                return None;
            }
            named(&folded[start..end]).map(|day| (start, end, day))
        })
    })?;
    let mut rest = Vec::new();
    let mut subject = false;
    for (i, &word) in words.iter().enumerate() {
        if (start..end).contains(&i) {
            continue;
        }
        rest.push(word);
        let lower = folded[i].as_str();
        let minute = lower.strip_suffix(['분', '分']).is_some_and(|s| !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit()));
        if i != clock && !minute && !matches!(lower, "오전" | "오후" | "am" | "pm" | "a.m." | "p.m." | "at" | "반" | "午前" | "午後" | "上午" | "下午") {
            subject = true;
        }
    }
    if !subject {
        return None;
    }
    let title = rest.join(" ");
    let due = day.iso();
    Some(Answer { kind: Kind::Reminder, words: format!("{title} · {}", &due[5..]), copy: title, due, ..Default::default() })
}

/// #RGB or #RRGGBB as 0xRRGGBB.
pub fn hex_colour(text: &str) -> Option<i32> {
    let digits = text.strip_prefix('#').filter(|d| d.bytes().all(|b| b.is_ascii_hexdigit()))?;
    match digits.len() {
        3 => i32::from_str_radix(&digits.chars().flat_map(|c| [c, c]).collect::<String>(), 16).ok(),
        6 => i32::from_str_radix(digits, 16).ok(),
        _ => None,
    }
}

/// A colour code in the other notation: "#1f7558" gives rgb(31, 117, 88), and the reverse.
fn colour(text: &str) -> Option<Answer> {
    let (colour, code) = if let Some(value) = hex_colour(text) {
        (value, format!("rgb({}, {}, {})", value >> 16, value >> 8 & 255, value & 255))
    } else {
        let rest = text.strip_prefix("rgb").filter(|rest| rest.chars().all(|c| c.is_ascii_digit() || "(), ".contains(c)))?;
        let parts: Vec<u8> = rest.split(|c: char| !c.is_ascii_digit()).filter(|part| !part.is_empty()).map(|part| part.parse().ok()).collect::<Option<_>>()?;
        let [r, g, b] = parts[..] else { return None };
        (i32::from(r) << 16 | i32::from(g) << 8 | i32::from(b), format!("#{r:02X}{g:02X}{b:02X}"))
    };
    Some(Answer { kind: Kind::Colour, colour, copy: code.clone(), words: code, ..Default::default() })
}

/// Random letters, digits and marks from Windows' generator, some of each; none that are easily taken for another.
fn random_password(length: usize) -> Option<String> {
    const KINDS: [&str; 4] = ["abcdefghijkmnpqrstuvwxyz", "ABCDEFGHJKLMNPQRSTUVWXYZ", "23456789", "!@#$%^&*-_=+?"];
    let all: Vec<u8> = KINDS.concat().into_bytes();
    let even = 256 / all.len() * all.len();
    for _ in 0..1000 {
        let mut made = String::new();
        while made.len() < length {
            let mut bytes = [0u8; 64];
            if unsafe { BCryptGenRandom(None, &mut bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) }.is_err() {
                return None;
            }
            // The uneven end of the range is thrown away.
            made.extend(bytes.iter().filter(|b| usize::from(**b) < even).map(|b| all[usize::from(*b) % all.len()] as char).take(length - made.len()));
        }
        if KINDS.iter().all(|kind| made.contains(|c| kind.contains(c))) {
            return Some(made);
        }
    }
    None
}

/// Only with a length or a word for making one: "비밀번호" alone looks for the settings.
fn password(text: &str) -> Option<Answer> {
    const MAKE: [&str; 8] = ["비밀번호 생성", "비밀번호 만들기", "랜덤 비밀번호", "random password", "generate password", "password generator", "パスワード生成", "生成密码"];
    let length = if MAKE.contains(&text) {
        16
    } else {
        let rest = ["비밀번호 생성 ", "비밀번호 ", "random password ", "password ", "パスワード ", "密码 "].iter().find_map(|word| text.strip_prefix(word))?;
        let digits = rest.strip_suffix('자').unwrap_or(rest);
        if digits.is_empty() || digits.len() > 2 || !digits.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        digits.parse().ok()?
    };
    let made = random_password((8..=64).contains(&length).then_some(length)?)?;
    Some(Answer { kind: Kind::Password, copy: made.clone(), words: made, ..Default::default() })
}

/// This PC's address on its own network, read from Windows; nothing is asked on the internet.
fn address(text: &str) -> Option<Answer> {
    const ASKED: [&str; 11] = ["ip", "내 ip", "ip 주소", "내 ip 주소", "아이피", "내 아이피", "my ip", "ip address", "my ip address", "ipアドレス", "ip地址"];
    if !ASKED.contains(&text) {
        return None;
    }
    let flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    let mut size = 32 * 1024u32;
    for _ in 0..3 {
        // Eight-byte items: the records hold pointers.
        let mut buffer = vec![0u64; size as usize / 8 + 1];
        let first = buffer.as_mut_ptr() as *mut IP_ADAPTER_ADDRESSES_LH;
        match unsafe { GetAdaptersAddresses(AF_INET.0.into(), flags, None, Some(first), &mut size) } {
            0 => return unsafe { best_address(first) },
            111 => continue, // ERROR_BUFFER_OVERFLOW: `size` says how much
            _ => return None,
        }
    }
    None
}

/// The one Windows sends through first: up, with a gateway, the lowest metric.
unsafe fn best_address(first: *const IP_ADAPTER_ADDRESSES_LH) -> Option<Answer> {
    let mut best: Option<&IP_ADAPTER_ADDRESSES_LH> = None;
    let mut next = first.as_ref();
    while let Some(each) = next {
        if each.OperStatus == IfOperStatusUp && !each.FirstGatewayAddress.is_null() && !each.FirstUnicastAddress.is_null() && best.is_none_or(|b| each.Ipv4Metric < b.Ipv4Metric) {
            best = Some(each);
        }
        next = each.Next.as_ref();
    }
    let best = best?;
    let socket = (best.FirstUnicastAddress.as_ref()?.Address.lpSockaddr as *const SOCKADDR_IN).as_ref()?;
    let bytes = socket.sin_addr.S_un.S_un_b;
    let copy = format!("{}.{}.{}.{}", bytes.s_b1, bytes.s_b2, bytes.s_b3, bytes.s_b4);
    let name = best.FriendlyName.to_string().unwrap_or_default();
    Some(Answer { kind: Kind::Address, words: format!("{copy} · {name}"), copy, ..Default::default() })
}

/// "qr https://example.com": the text as it was typed.
fn qr_code(query: &str) -> Option<Answer> {
    let said = tidy(query);
    let small = lower(said);
    let word = ["qr코드 ", "qr 코드 ", "qr code ", "qr ", "큐알코드 ", "큐알 ", "qrコード ", "二维码 "].into_iter().find(|word| small.starts_with(word))?;
    let (at, _) = said.char_indices().nth(word.chars().count())?;
    let text = tidy(&said[at..]);
    qr::make(text)?;
    Some(Answer { kind: Kind::Qr, copy: text.into(), words: text.into(), ..Default::default() })
}

/// The network as a code to scan, or why there is none.
fn network(text: &str, lang: i32) -> Option<Answer> {
    if !wifi_share::asked(text) {
        return None;
    }
    let told = |words: [&str; 4]| Answer { kind: Kind::State, words: say(lang, words).into(), copy: say(lang, words).into(), ..Default::default() };
    Some(match wifi_share::read() {
        wifi_share::Reply::Code { text, words } if qr::make(&text).is_some() => Answer { kind: Kind::Qr, copy: text, words, ..Default::default() },
        wifi_share::Reply::Account => told(["계정으로 로그인하는 네트워크는 공유할 수 없습니다", "A network joined with an account can’t be shared", "アカウントで接続するネットワークは共有できません", "无法共享需要账户登录的网络"]),
        _ => told(["공유할 Wi-Fi 연결을 찾지 못했습니다", "No Wi-Fi connection to share was found", "共有できる Wi-Fi 接続が見つかりません", "找不到可共享的 Wi-Fi 连接"]),
    })
}

/// What this PC does at once (files::Task). Only the whole question: "lock" yes, "lock screen settings" no.
fn pc_task(text: &str, lang: i32) -> Option<Answer> {
    const SAID: [(&str, [&str; 4]); 9] = [
        ("잠금|pc 잠금|화면 잠금|잠그기|lock|lock pc|ロック|锁定", ["PC 잠그기", "Lock this PC", "この PC をロック", "锁定此电脑"]),
        ("절전|절전 모드|잠자기|sleep|スリープ|睡眠", ["절전 모드로 전환", "Put this PC to sleep", "スリープにする", "进入睡眠状态"]),
        ("화면 끄기|모니터 끄기|화면끄기|screen off|turn off screen|画面を消す|画面オフ|关闭屏幕", ["화면 끄기", "Turn off the screen", "画面を消す", "关闭屏幕"]),
        ("휴지통|recycle bin|trash|ごみ箱|回收站", ["휴지통 열기", "Open the Recycle Bin", "ごみ箱を開く", "打开回收站"]),
        ("휴지통 비우기|휴지통비우기|empty recycle bin|empty trash|ごみ箱を空にする|清空回收站", ["휴지통 비우기", "Empty the Recycle Bin", "ごみ箱を空にする", "清空回收站"]),
        ("글자 추출|화면 글자 복사|텍스트 추출|글자 복사|글자 인식|ocr|copy text from screen|文字認識|文字识别", ["화면에서 글자 복사", "Copy text off the screen", "画面から文字をコピー", "从屏幕复制文字"]),
        ("색 추출|색상 추출|색 뽑기|스포이드|스포이트|화면 색 추출|color picker|colour picker|pick color|カラーピッカー|取色|取色器", ["화면에서 색 추출", "Pick a colour off the screen", "画面から色を取得", "从屏幕取色"]),
        ("화면 고정|화면 조각 고정|화면 핀|pin screen|pin screenshot|画面を固定|固定截图", ["화면 조각을 위에 고정", "Keep a piece of the screen on top", "画面の一部を手前に固定", "将屏幕片段置顶"]),
        ("화면 자|눈금자|길이 재기|크기 재기|ruler|measure|定規|标尺", ["화면에서 크기 재기", "Measure on the screen", "画面上で測る", "在屏幕上测量"]),
    ];
    let task = SAID.iter().position(|(words, _)| words.split('|').any(|word| word == text))?;
    Some(Answer { kind: Kind::Pc, task: task as i32, words: say(lang, SAID[task].1).into(), ..Default::default() })
}

fn exchange(text: &str, lang: i32) -> Option<Answer> {
    let made = money::answer(text, lang)?;
    let plain = |conversion: bool, words: [&str; 4]| Answer { kind: Kind::Money, conversion, words: say(lang, words).into(), ..Default::default() };
    Some(match made {
        money::Reply::Loading => plain(true, ["환율을 불러오는 중…", "Getting the rates…", "為替レートを取得中…", "正在获取汇率…"]),
        money::Reply::Failed => plain(false, ["환율을 불러오지 못했습니다", "Couldn’t get the rates", "為替レートを取得できません", "无法获取汇率"]),
        money::Reply::Done { value, words } => Answer { kind: Kind::Money, value, words, ..Default::default() },
    })
}

/// A plan for later, the windows' places, or chance.
fn later(text: &str, query: &str, lang: i32) -> Option<Answer> {
    if power_plan::cancels(text) {
        let words = say(lang, ["예약한 종료 취소", "Call off the planned shutdown", "予約したシャットダウンを取り消す", "取消已预约的关机"]).into();
        return Some(Answer { kind: Kind::Power, words, ..Default::default() });
    }
    if let Some(plan) = power_plan::plan(text, power_plan::seconds_today(), lang, length, spoken) {
        return Some(Answer { kind: Kind::Power, task: plan.act as i32, seconds: plan.seconds, words: plan.words, ..Default::default() });
    }
    if let Some((task, copy)) = layouts::asked(text, query) {
        return Some(Answer { kind: Kind::Layout, task: task as i32, copy, ..Default::default() });
    }
    if let Some(words) = ports::answer(text, lang) {
        return Some(Answer { kind: Kind::Port, copy: words.clone(), words, ..Default::default() });
    }
    if let Some(words) = texts::make(tidy(query), lang) {
        return Some(Answer { kind: Kind::Text, copy: words.clone(), words, ..Default::default() });
    }
    if let Some((words, conversion)) = heavy::answer(text, lang) {
        return Some(Answer { kind: Kind::Heavy, conversion, words, ..Default::default() });
    }
    if let Some((words, copy)) = close_app::answer(text, lang) {
        return Some(Answer { kind: Kind::Close, words, copy, ..Default::default() });
    }
    let words = chance::draw(text, tidy(query), lang)?;
    Some(Answer { kind: Kind::Chance, copy: words.clone(), words, ..Default::default() })
}

pub fn answer(query: &str, today: Day, lang: i32) -> Answer {
    // May be longer than the rest.
    if let Some(code) = qr_code(query) {
        return code;
    }
    let small = lower(query);
    let text = tidy(&small);
    if text.is_empty() || text.encode_utf16().count() > 120 {
        return Answer::default();
    }
    pc_task(text, lang)
        .or_else(|| network(text, lang))
        .or_else(|| room::answer(text, lang).map(|words| Answer { kind: Kind::State, copy: words.clone(), words, ..Default::default() }))
        .or_else(|| moments::answer(text, lang, length, spoken).map(|(words, copy)| Answer { kind: Kind::Date, words, copy, ..Default::default() }))
        .or_else(|| ping::answer(text, lang).map(|(words, conversion)| Answer { kind: Kind::Ping, conversion, copy: words.clone(), words, ..Default::default() }))
        .or_else(|| holidays::answer(text, today, lang).map(|(words, copy)| Answer { kind: Kind::Date, words, copy, ..Default::default() }))
        .or_else(|| later(text, query, lang))
        .or_else(|| session(text, lang))
        .or_else(|| reminder(query, today))
        .or_else(|| colour(text))
        .or_else(|| password(text))
        .or_else(|| address(text))
        .or_else(|| convert(text))
        .or_else(|| exchange(text, lang))
        .or_else(|| dates::answer(text, today, lang).or_else(|| lunar::answer(text, today, lang)).map(|(words, copy)| Answer { kind: Kind::Date, words, copy, ..Default::default() }))
        .or_else(|| sites::look(query, lower, lang).map(|(words, copy)| Answer { kind: Kind::Web, words, copy, ..Default::default() }))
        .or_else(|| noted(query, today))
        .or_else(|| {
            let value = Calc::run(&normalized(text)?)?;
            Some(Answer { kind: Kind::Sum, value, words: format!("= {}", number(value)), ..Default::default() })
        })
        .unwrap_or_default()
}

/// Shown while nothing is typed, in the four languages.
pub const EXAMPLES: [[&str; 4]; 23] = [
    ["도쿄 시간", "time in tokyo", "東京 時間", "东京 时间"],
    ["30평", "100 km/h", "100 km/h", "100 km/h"],
    ["타이머 10분", "timer 10 min", "timer 10 min", "timer 10 min"],
    ["30분 뒤 종료", "shut down in 30 min", "シャットダウン 23:30", "关机 23:30"],
    ["1시간 뒤 음악 멈춤", "stop music in 1 hour", "音楽を停止 23:30", "停止音乐 23:30"],
    ["다음 공휴일", "next korean holiday", "韓国の祝日", "韩国节假日"],
    ["무거운 앱", "heavy apps", "重いアプリ", "内存占用"],
    ["음력 8월 15일", "lunar 8/15", "旧暦 8月15日", "农历 8月15日"],
    ["글자 수 안녕하세요", "character count hello", "文字数 こんにちは", "字数 你好"],
    ["와이파이 공유", "share wifi", "wi-fi 共有", "分享 wifi"],
    ["9:30 + 2시간 15분", "9:30 + 2 h 15 min", "9:30 + 90 min", "9:30 + 90 min"],
    ["남은 용량", "disk space", "空き容量", "剩余空间"],
    ["유튜브 고양이", "youtube cats", "youtube 猫", "youtube 猫"],
    ["100달러", "100 eur", "100 usd", "100 usd"],
    ["글자 추출", "ocr", "ocr", "ocr"],
    ["화면 고정", "pin screen", "画面を固定", "固定截图"],
    ["화면 자", "ruler", "定規", "标尺"],
    ["창 배치 저장", "save window layout", "ウィンドウ配置を保存", "保存窗口布局"],
    ["100일 후", "100 days later", "100日後", "100天后"],
    ["비밀번호 16", "password 16", "パスワード 16", "密码 16"],
    ["qr https://example.com", "qr https://example.com", "qr https://example.com", "qr https://example.com"],
    ["내 ip", "my ip", "my ip", "my ip"],
    ["#1F7558", "#1F7558", "#1F7558", "#1F7558"],
];

#[repr(C)]
pub struct OtbAnswer {
    kind: i32,
    conversion: i32,
    task: i32,
    colour: i32,
    value: f64,
    seconds: f64,
    copy: OtbText,
    due: OtbText,
    words: OtbText,
}

impl OtbAnswer {
    pub fn none() -> OtbAnswer {
        OtbAnswer { kind: 0, conversion: 0, task: 0, colour: 0, value: 0., seconds: 0., copy: OtbText::EMPTY, due: OtbText::EMPTY, words: OtbText::EMPTY }
    }

    pub fn snippet(task: i32, name: String, text: String, words: String) -> OtbAnswer {
        OtbAnswer { kind: Kind::Snippet as i32, task, copy: text.into(), due: name.into(), words: words.into(), ..OtbAnswer::none() }
    }
}

/// # Safety
/// `query` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_answer(query: *const u16, len: usize, lang: i32) -> OtbAnswer {
    let made = answer(&string(query, len), Day::today(), lang);
    OtbAnswer {
        kind: made.kind as i32,
        conversion: made.conversion.into(),
        task: made.task,
        colour: made.colour,
        value: made.value,
        seconds: made.seconds,
        copy: made.copy.into(),
        due: made.due.into(),
        words: made.words.into(),
    }
}

#[no_mangle]
pub extern "C" fn otb_answer_number(value: f64) -> OtbText {
    number(value).into()
}

/// Example `index` in the language; empty past the last one.
#[no_mangle]
pub extern "C" fn otb_answer_example(index: usize, lang: i32) -> OtbText {
    EXAMPLES.get(index).map_or(OtbText::EMPTY, |words| say(lang, *words).into())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ask(query: &str) -> Answer {
        crate::money::otb_money_probe();
        answer(query, Day { year: 2026, month: 12, day: 25 }, 0)
    }

    /// Pieces of real questions put together at random: a panic in here would take the whole app with it.
    #[test]
    fn nothing_breaks_it() {
        let odd = ["", " ", "0", "1", "-1", "9:30", "24:00", "00", "99999999999999999999", "1e308", "0.0000001", "2027-02-30", "2월 30일", "13월 1일", "12월 31일", "윤6월 1일", "+", "-", "*", "/", "^", "%", "(", ")", "~", ":", ",", ".", "=", "의", "부터", "까지", "뒤", "전", "분", "시간", "초", "일", "년", "개월", "시", "반", "오후", "pm", "to", "k", "é", "İ", "ß", "😀", "\u{301}", "\u{0}", "%E", "%ED%95", "#12", "#ffffff", "rgb(", "==", "닫기", "chrome", "공휴일", "연휴"];
        let pieces: Vec<&str> = EXAMPLES.iter().flatten().flat_map(|text| std::iter::once(*text).chain(text.split(' '))).chain(odd).collect();
        let mut state = 0x9E37_79B9_7F4A_7C15u64;
        let mut next = |below: usize| {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            (state >> 16) as usize % below
        };
        let mut rounds = 0;
        let began = std::time::Instant::now();
        while rounds < 200_000 && began.elapsed().as_secs() < 8 {
            let mut query = String::new();
            for _ in 0..1 + next(5) {
                query += pieces[next(pieces.len())];
                if next(3) > 0 {
                    query.push(' ');
                }
            }
            let lang = next(4) as i32;
            if std::panic::catch_unwind(|| answer(&query, Day { year: 2026, month: 12, day: 31 }, lang)).is_err() {
                panic!("{query:?} in {lang}");
            }
            rounds += 1;
        }
        println!("{rounds} questions");
    }

    #[test]
    fn sums_and_units() {
        for (query, wanted) in [
            ("12*3+4", 40.), ("(2+3)^2", 25.), ("2^3^2", 512.), ("240 x 1.1", 264.), ("18% of 240", 43.2), ("240의 18%", 43.2), ("240 + 10%", 264.),
            ("240 - 25%", 180.), ("1,200 / 4", 300.), ("-3 * -2", 6.), ("10 ÷ 4", 2.5), ("7 × 6 =", 42.), ("10km", 6.21371), ("5 ft to cm", 152.4),
            ("13 in", 33.02), ("13 in in cm", 33.02), ("72°F", 22.2222), ("-40 c to f", -40.), ("30평", 99.1736), ("84m² 몇 평", 25.41),
            ("27인치를 센티로", 68.58), ("1.5 tb to gb", 1536.), ("1,000 kg -> lb", 2204.62), ("100 km/h", 62.1371),
        ] {
            let made = ask(query);
            assert_eq!(made.kind, Kind::Sum, "{query}");
            assert!((made.value - wanted).abs() < 1e-9 * wanted.abs().max(1.), "{query} = {}", made.value);
        }
    }

    #[test]
    fn sessions() {
        for (query, kind, seconds) in [
            ("타이머 10분", Kind::Timer, 600.), ("10분 타이머", Kind::Timer, 600.), ("타이머 1시간 30분", Kind::Timer, 5400.), ("timer 90s", Kind::Timer, 90.),
            ("Timer 5 min", Kind::Timer, 300.), ("집중", Kind::Focus, 1500.), ("집중 50", Kind::Focus, 3000.), ("focus 45 min", Kind::Focus, 2700.),
        ] {
            let made = ask(query);
            assert_eq!((made.kind, made.seconds), (kind, seconds), "{query}");
        }
        assert_eq!(ask("타이머 1시간 30분").words, "1시간 30분 타이머 시작");
    }

    #[test]
    fn other_questions_are_left_alone() {
        for query in [
            "42", "5g", "화면 잠금 설정", "|", "#12", "#ggg", "rgb(1, 2)", "rgb(1, 2, 300)", "rgb lights", "비밀번호", "qr", "ip 설정", "비밀번호 변경", "password 4",
            "password 99", "할 일", "todoist", "리마인더", "16gb", "3m", "10 kg to km", "365 days", "7zip", "2 in 1", "-5", "chrome", "1/0", "(2+3", "타이머", "xbox",
            "windows 11", "", "   ", "((((((((((", "1..2+3",
        ] {
            assert_eq!(ask(query).kind, Kind::None, "{query}");
        }
        assert_eq!(ask(&"(".repeat(119)).kind, Kind::None);
    }

    #[test]
    fn pc_commands() {
        for (index, query) in ["잠금", "Sleep", "화면 끄기", "휴지통", "휴지통 비우기", "글자 추출", "색 추출", "화면 고정", "화면 자"].iter().enumerate() {
            let made = ask(query);
            assert_eq!((made.kind, made.task as usize), (Kind::Pc, index), "{query}");
        }
    }

    #[test]
    fn reminders_keep_their_letters() {
        let milk = ask("할 일 Milk 사기");
        assert_eq!((milk.kind, milk.copy.as_str(), milk.due.as_str()), (Kind::Reminder, "Milk 사기", ""));
        let call = ask("todo tomorrow Call Kim");
        assert_eq!((call.copy.as_str(), call.due.as_str(), call.words.as_str()), ("Call Kim", "2026-12-26", "Call Kim · 12-26"));
    }

    #[test]
    fn plans_need_a_day_a_time_and_a_matter() {
        // It is Friday, 25 December 2026.
        for (asked, title, due) in [
            ("내일 오후 3시 치과", "오후 3시 치과", "2026-12-26"),
            ("월요일 10시 Team 회의", "10시 Team 회의", "2026-12-28"),
            ("금요일 10시 회의", "10시 회의", "2027-01-01"),
            ("12월 28일 7시 저녁 약속", "7시 저녁 약속", "2026-12-28"),
            ("Dentist tomorrow 3 pm", "Dentist 3 pm", "2026-12-26"),
            ("치과 내일 오후 3시 반", "치과 오후 3시 반", "2026-12-26"),
            ("다음 주 일요일 정오 산책", "정오 산책", "2027-01-03"),
            ("내일 3시에 전화", "3시에 전화", "2026-12-26"),
            ("내일 자정 백업", "자정 백업", "2026-12-26"),
            ("회의 2027년 1월 2일 오후3시20분", "회의 오후3시20분", "2027-01-02"),
            ("Lunch on Monday at noon", "Lunch at noon", "2026-12-28"),
            ("Dentist 3pm tomorrow", "Dentist 3pm", "2026-12-26"),
            ("tomorrow 15:30 call Kim", "15:30 call Kim", "2026-12-26"),
        ] {
            let made = ask(asked);
            assert_eq!((made.kind, made.copy.as_str(), made.due.as_str()), (Kind::Reminder, title, due), "{asked}");
        }
        for other in ["내일 치과", "내일 오후 3시", "오늘 날씨", "3시 회의", "내일 3시간 공부", "tomorrow 3pm", "today", "내일 11:234 a",
            "내일 오후 13시 회의", "내일 10시 77분 회의", "tomorrow 3 pm", "tomorrow 3:65 meeting", "today 15pm lunch", "내일 정오", "다음 주 일요일 정오"] {
            assert_ne!(ask(other).kind, Kind::Reminder, "{other}");
        }
    }

    #[test]
    fn colours_passwords_and_codes() {
        let made = ask("#1F7558");
        assert_eq!((made.kind, made.copy.as_str(), made.colour), (Kind::Colour, "rgb(31, 117, 88)", 0x1F7558));
        assert_eq!(ask("rgb(31, 117, 88)").copy, "#1F7558");
        assert_eq!(ask("#fff").copy, "rgb(255, 255, 255)");
        let (a, b) = (ask("비밀번호 20자"), ask("비밀번호 20"));
        assert_eq!((a.kind, a.copy.len(), b.copy.len()), (Kind::Password, 20, 20));
        assert_ne!(a.copy, b.copy);
        assert_eq!(ask("random password").copy.len(), 16);
        let code = ask("QR https://Example.com/A");
        assert_eq!((code.kind, code.copy.as_str()), (Kind::Qr, "https://Example.com/A"));
    }

    #[test]
    fn examples_are_answered() {
        for words in EXAMPLES {
            for word in words {
                // Without a network there is no address to tell.
                assert!(ask(word).kind != Kind::None || word.contains("ip"), "{word}");
            }
        }
    }

    #[test]
    fn numbers_as_shown() {
        for (value, wanted) in [(1234567.5, "1,234,567.5"), (0., "0"), (-1200., "-1,200"), (0.1 + 0.2, "0.3"), (1e10, "1e+10"), (999., "999"), (1.5e-7, "1.5e-07"), (1e-13, "0")] {
            assert_eq!(number(value), wanted);
        }
    }
}
