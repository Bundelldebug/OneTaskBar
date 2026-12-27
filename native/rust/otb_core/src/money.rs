//! "100달러", "5000엔 원으로", "환율 유로": the European Central Bank's daily rates, asked for only when such a question is
//! typed and kept for a few hours. Nothing of the question is sent.

use crate::ffi::{say, wide};
use crate::files::aside;
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::core::{w, PCWSTR};
use windows::Win32::Networking::WinHttp::{
    WinHttpCloseHandle, WinHttpConnect, WinHttpOpen, WinHttpOpenRequest, WinHttpReadData, WinHttpReceiveResponse, WinHttpSendRequest, WinHttpSetTimeouts, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
    WINHTTP_FLAG_SECURE,
};

struct Coin {
    code: &'static str,
    said: &'static str,
    whole: bool, // written without cents
}

const fn coin(code: &'static str, said: &'static str, whole: bool) -> Coin {
    Coin { code, said, whole }
}

const COINS: [Coin; 16] = [
    coin("KRW", "원|원화|한화|won|₩|krw|ウォン|韩元", true),
    coin("USD", "달러|미국 달러|불|dollar|dollars|bucks|$|usd|ドル|美元", false),
    coin("JPY", "엔|엔화|일본 엔|yen|¥|jpy|円|日元", true),
    coin("EUR", "유로|유로화|euro|euros|€|eur|ユーロ|欧元", false),
    coin("CNY", "위안|위안화|yuan|rmb|cny|人民元|元|人民币", false),
    coin("GBP", "파운드화|영국 파운드|£|gbp|ポンド|英镑", false),
    coin("AUD", "호주 달러|호주달러|aud", false),
    coin("CAD", "캐나다 달러|캐나다달러|cad", false),
    coin("HKD", "홍콩 달러|홍콩달러|hkd", false),
    coin("SGD", "싱가포르 달러|싱가포르달러|sgd", false),
    coin("CHF", "프랑|스위스 프랑|chf", false),
    coin("THB", "바트|baht|thb", false),
    coin("PHP", "페소|필리핀 페소|php", false),
    coin("INR", "루피|rupee|rupees|inr", false),
    coin("IDR", "루피아|rupiah|idr", true),
    coin("TRY", "리라|lira|try", false),
];

#[derive(Clone, Default)]
struct Rates {
    /// How much of each one US dollar is.
    each: Vec<(String, f64)>,
    date: String,
}

struct Kept {
    rates: Option<Rates>,
    asked: Option<Instant>,
    loading: bool,
}

static KEPT: Mutex<Kept> = Mutex::new(Kept { rates: None, asked: None, loading: false });

#[derive(Debug, PartialEq)]
pub enum Reply {
    Loading,
    Failed,
    Done { value: f64, words: String },
}

fn named(name: &str) -> Option<&'static Coin> {
    COINS.iter().find(|coin| coin.said.split('|').any(|word| word == name))
}

/// "1만", "3천5백" is left alone; "2.5만", "10,000".
fn amount(text: &str) -> Option<f64> {
    let (digits, scale) = [("만", 1e4), ("천", 1e3), ("억", 1e8), ("백만", 1e6), ("万", 1e4), ("k", 1e3)]
        .iter()
        .rev()
        .find_map(|(word, scale)| text.strip_suffix(word).map(|rest| (rest.trim(), *scale)))
        .unwrap_or((text, 1.));
    let digits = digits.replace(',', "");
    if digits.is_empty() || !digits.starts_with(|c: char| c.is_ascii_digit()) || !digits.bytes().all(|b| b.is_ascii_digit() || b == b'.') {
        return None;
    }
    digits.parse::<f64>().ok().map(|n| n * scale).filter(|n| *n > 0. && *n < 1e15)
}

/// "100달러", "$100", "100 usd": how much of what.
fn sum(text: &str) -> Option<(f64, &'static Coin)> {
    let text = text.trim();
    for sign in ['$', '€', '£', '¥', '₩'] {
        if let Some(rest) = text.strip_prefix(sign) {
            return Some((amount(rest.trim())?, named(&sign.to_string())?));
        }
    }
    // The name starts at the first place where what is left is one.
    text.char_indices().filter(|(at, _)| *at > 0).find_map(|(at, _)| Some((amount(text[..at].trim())?, named(text[at..].trim())?)))
}

/// The question, without its answer. `lang` decides what it becomes when that is not said.
fn asked(text: &str, lang: i32) -> Option<(f64, &'static Coin, &'static Coin)> {
    let home = say(lang, ["KRW", "USD", "JPY", "CNY"]);
    let code = |code: &str| COINS.iter().find(|coin| coin.code == code);
    let other = |from: &Coin| code(if from.code != home { home } else if home == "USD" { "EUR" } else { "USD" });
    if let Some(name) = ["환율", "exchange rate", "為替", "汇率"].iter().find_map(|word| text.strip_prefix(word).or_else(|| text.strip_suffix(word))) {
        let name = name.trim();
        let from = if name.is_empty() { code(if home == "USD" { "EUR" } else { "USD" })? } else { named(name).or_else(|| sum(name).map(|s| s.1))? };
        return Some((sum(name).map_or(if from.code == "JPY" || from.code == "IDR" { 100. } else { 1. }, |s| s.0), from, other(from)?));
    }
    if let Some((count, from)) = sum(text) {
        return Some((count, from, other(from)?)).filter(|_| from.code != home);
    }
    let (left, right) = [" to ", " in ", "->", "=", "를 ", "을 ", "은 ", "는 ", " "].iter().filter_map(|mark| text.rsplit_once(mark)).find(|(left, _)| sum(left).is_some())?;
    let right = right.trim().trim_start_matches("몇 ").trim_start_matches('몇');
    let to = named(right).or_else(|| ["으로", "로", "は", "?"].iter().find_map(|tail| right.strip_suffix(tail)).and_then(|name| named(name.trim())))?;
    let (count, from) = sum(left)?;
    (from.code != to.code).then_some((count, from, to))
}

fn written(value: f64, whole: bool) -> String {
    // Small sums keep enough figures to say something.
    let places = if value < 1. { 4 } else if whole && value >= 100. { 0 } else { 2 };
    let text = format!("{value:.places$}");
    let text = text.parse::<f64>().map_or(text, crate::answers::number);
    text
}

fn read(json: &[u8]) -> Option<Rates> {
    let all: serde_json::Value = serde_json::from_slice(json).ok()?;
    let mut each: Vec<(String, f64)> = all["rates"].as_object()?.iter().filter_map(|(code, rate)| Some((code.clone(), rate.as_f64().filter(|r| *r > 0.)?))).collect();
    if all["base"].as_str() != Some("USD") || each.len() < 5 {
        return None;
    }
    each.push(("USD".into(), 1.));
    Some(Rates { each, date: all["date"].as_str()?.to_string() })
}

fn fetch() -> Option<Vec<u8>> {
    unsafe {
        let session = WinHttpOpen(w!("OneTaskBar"), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, PCWSTR::null(), PCWSTR::null(), 0);
        if session.is_null() {
            return None;
        }
        let _ = WinHttpSetTimeouts(session, 4000, 4000, 4000, 6000);
        let host = WinHttpConnect(session, w!("api.frankfurter.dev"), 443, 0);
        let page = wide("/v1/latest?base=USD");
        let request = if host.is_null() { core::ptr::null_mut() } else { WinHttpOpenRequest(host, w!("GET"), PCWSTR(page.as_ptr()), PCWSTR::null(), PCWSTR::null(), core::ptr::null(), WINHTTP_FLAG_SECURE) };
        let mut body = None;
        if !request.is_null() && WinHttpSendRequest(request, None, None, 0, 0, 0).is_ok() && WinHttpReceiveResponse(request, core::ptr::null_mut()).is_ok() {
            let mut all = Vec::new();
            let mut part = [0u8; 4096];
            loop {
                let mut got = 0;
                if WinHttpReadData(request, part.as_mut_ptr() as *mut _, part.len() as u32, &mut got).is_err() || all.len() > 64 * 1024 {
                    all.clear();
                    break;
                }
                if got == 0 {
                    break;
                }
                all.extend_from_slice(&part[..got as usize]);
            }
            body = Some(all);
        }
        for handle in [request, host, session] {
            if !handle.is_null() {
                let _ = WinHttpCloseHandle(handle);
            }
        }
        body
    }
}

fn kept() -> std::sync::MutexGuard<'static, Kept> {
    KEPT.lock().unwrap_or_else(|broken| broken.into_inner())
}

/// The rates kept, and asks for new ones when they are old. None yet: `Err` says whether they are on their way.
fn rates() -> Result<Rates, bool> {
    let mut all = kept();
    let wait = Duration::from_secs(if all.rates.is_some() { 6 * 3600 } else { 20 });
    if !all.loading && all.asked.is_none_or(|at| at.elapsed() > wait) {
        all.loading = true;
        all.asked = Some(Instant::now());
        let started = aside("exchange rates", || {
            let made = fetch().and_then(|body| read(&body));
            let mut all = kept();
            all.loading = false;
            if made.is_some() {
                all.rates = made;
            }
        });
        if !started {
            all.loading = false;
        }
    }
    all.rates.clone().ok_or(all.loading)
}

fn worked_out(rates: &Rates, count: f64, from: &Coin, to: &Coin) -> Option<(f64, String)> {
    let rate = |code: &str| rates.each.iter().find(|(each, _)| each == code).map(|(_, rate)| *rate);
    let value = count / rate(from.code)? * rate(to.code)?;
    let day = rates.date.get(5..).unwrap_or_default().replace('-', ".");
    Some((value, format!("{} {} = {} {} · {day}", written(count, from.whole), from.code, written(value, to.whole), to.code)))
}

pub fn answer(text: &str, lang: i32) -> Option<Reply> {
    let (count, from, to) = asked(text, lang)?;
    Some(match rates() {
        Ok(rates) => worked_out(&rates, count, from, to).map_or(Reply::Failed, |(value, words)| Reply::Done { value, words }),
        Err(true) => Reply::Loading,
        Err(false) => Reply::Failed,
    })
}

/// The rates are still on their way: ask again a little later.
#[no_mangle]
pub extern "C" fn otb_money_loading() -> bool {
    kept().loading || crate::heavy::loading() || crate::ping::loading()
}

/// For the checks: these rates instead of the ones on the internet.
#[no_mangle]
pub extern "C" fn otb_money_probe() {
    let mut all = kept();
    all.asked = Some(Instant::now());
    all.rates = read(br#"{"base":"USD","date":"2026-12-24","rates":{"KRW":1300,"JPY":160,"EUR":0.8,"CNY":7,"GBP":0.75,"THB":34}}"#);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn questions() {
        for (text, wanted) in [
            ("100달러", (100., "USD", "KRW")), ("$1,500", (1500., "USD", "KRW")), ("5000엔 원으로", (5000., "JPY", "KRW")), ("5000엔을 달러로", (5000., "JPY", "USD")),
            ("10만원 달러", (100_000., "KRW", "USD")), ("3 eur to gbp", (3., "EUR", "GBP")), ("환율 유로", (1., "EUR", "KRW")), ("엔 환율", (100., "JPY", "KRW")),
            ("환율", (1., "USD", "KRW")), ("2.5만 엔", (25_000., "JPY", "KRW")), ("100 호주 달러", (100., "AUD", "KRW")), ("50 파운드화", (50., "GBP", "KRW")), ("100달러는 몇 엔?", (100., "USD", "JPY")),
        ] {
            let made = asked(text, 0).map(|(count, from, to)| (count, from.code, to.code));
            assert_eq!(made, Some(wanted), "{text}");
        }
        for text in ["달러", "10000원", "100", "달러구트 꿈 백화점", "원피스", "100 파운드", "3유로파", "환율 앱", "7zip", "5 try hard", "원", "100달러 원피스"] {
            assert!(asked(text, 0).is_none(), "{text}");
        }
        assert_eq!(asked("100 usd", 1).map(|q| q.2.code), None);
        assert_eq!(asked("100 eur", 1).map(|q| q.2.code), Some("USD"));
    }

    /// Asks the internet: run by hand with `--ignored`.
    #[test]
    #[ignore]
    fn rates_from_the_bank() {
        let rates = fetch().and_then(|body| read(&body)).expect("rates");
        let (won, words) = worked_out(&rates, 100., named("달러").unwrap(), named("원").unwrap()).unwrap();
        assert!((50_000. ..500_000.).contains(&won), "{words}");
        for coin in &COINS {
            assert!(rates.each.iter().any(|(code, _)| code == coin.code), "{}", coin.code);
        }
    }

    #[test]
    fn sums() {
        let rates = read(br#"{"base":"USD","date":"2026-12-24","rates":{"KRW":1300,"JPY":160,"EUR":0.8,"CNY":7,"GBP":0.75}}"#).unwrap();
        let say = |text: &str| asked(text, 0).and_then(|(count, from, to)| worked_out(&rates, count, from, to)).map(|made| made.1);
        assert_eq!(say("100달러").as_deref(), Some("100 USD = 130,000 KRW · 12.24"));
        assert_eq!(say("1000원 달러").as_deref(), Some("1,000 KRW = 0.7692 USD · 12.24"));
        assert_eq!(say("100 바트"), None);
        assert!(read(b"{}").is_none() && read(b"<html>").is_none());
    }
}
