//! "핑 google.com": how long a host takes to answer. Asked on a worker, and only once the typing has stopped.

use crate::ffi::say;
use crate::files::aside;
use core::ffi::c_void;
use std::net::{IpAddr, Ipv4Addr, ToSocketAddrs};
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::Win32::NetworkManagement::IpHelper::{IcmpCloseHandle, IcmpCreateFile, IcmpSendEcho, ICMP_ECHO_REPLY};

const TIMES: usize = 4;

#[derive(Clone, PartialEq, Debug)]
enum Found {
    Waiting,
    Unknown,
    /// The address, and what each question took; none for one without an answer.
    Times(Ipv4Addr, Vec<Option<u32>>),
}

static LAST: Mutex<Option<(String, Instant, Found)>> = Mutex::new(None);

fn last() -> std::sync::MutexGuard<'static, Option<(String, Instant, Found)>> {
    LAST.lock().unwrap_or_else(|broken| broken.into_inner())
}

/// The host after the word; "핑" alone asks one that is always there, to see whether the internet is.
fn asked(text: &str) -> Option<&str> {
    if ["핑", "ping", "인터넷 확인", "인터넷 연결 확인"].contains(&text) {
        return Some("1.1.1.1");
    }
    let host = ["핑 ", "ping "].iter().find_map(|word| text.strip_prefix(word))?.trim();
    let host = host.strip_prefix("https://").or_else(|| host.strip_prefix("http://")).unwrap_or(host);
    let host = host.split('/').next()?;
    let sound = host.len() <= 253 && host.contains('.') && host.split('.').all(|part| !part.is_empty() && part.len() <= 63 && part.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-'));
    (host == "localhost" || sound).then_some(host)
}

fn once(to: Ipv4Addr) -> Option<u32> {
    // Room for the reply, the data it brings back and an error message.
    let mut reply = [0u64; 16];
    let data = [0x4fu8; 32];
    unsafe {
        let handle = IcmpCreateFile().ok()?;
        let count = IcmpSendEcho(handle, u32::from_ne_bytes(to.octets()), data.as_ptr() as *const c_void, data.len() as u16, None, reply.as_mut_ptr() as *mut c_void, size_of_val(&reply) as u32, 1000);
        _ = IcmpCloseHandle(handle);
        let first = &*(reply.as_ptr() as *const ICMP_ECHO_REPLY);
        (count > 0 && first.Status == 0).then_some(first.RoundTripTime)
    }
}

fn ask(host: &str, wanted: impl Fn() -> bool) -> Found {
    let address = (host, 0u16).to_socket_addrs().ok().and_then(|mut all| all.find_map(|at| if let IpAddr::V4(at) = at.ip() { Some(at) } else { None }));
    let Some(address) = address else { return Found::Unknown };
    let mut times = Vec::new();
    for n in 0..TIMES {
        if !wanted() {
            break;
        }
        if n > 0 {
            std::thread::sleep(Duration::from_millis(120));
        }
        times.push(once(address));
    }
    Found::Times(address, times)
}

fn told(found: &Found, lang: i32) -> String {
    match found {
        Found::Waiting => say(lang, ["응답을 기다리는 중…", "Waiting for an answer…", "応答を待っています…", "正在等待响应…"]).into(),
        Found::Unknown => say(lang, ["주소를 찾지 못했습니다", "The address was not found", "アドレスが見つかりません", "找不到该地址"]).into(),
        Found::Times(address, times) => {
            let came: Vec<u32> = times.iter().flatten().copied().collect();
            if came.is_empty() {
                return format!("{} · {address}", say(lang, ["응답 없음", "No answer", "応答なし", "无响应"]));
            }
            let middle = f64::from(came.iter().sum::<u32>()) / came.len() as f64;
            let shown = if middle < 1. { "< 1 ms".into() } else { format!("{middle:.0} ms") };
            let lost = if came.len() < times.len() { say(lang, [" · {}번 중 {}번 응답", " · {} sent, {} answered", " · {} 回中 {} 回応答", " · 发送 {} 次，响应 {} 次"]).replacen("{}", &times.len().to_string(), 1).replacen("{}", &came.len().to_string(), 1) } else { String::new() };
            format!("{shown} · {address}{lost}")
        }
    }
}

/// The words, and whether the answer is still to come.
pub fn answer(text: &str, lang: i32) -> Option<(String, bool)> {
    let host = asked(text)?;
    let mut kept = last();
    if let Some((of, at, found)) = kept.as_ref() {
        if of == host && (*found == Found::Waiting || at.elapsed() < Duration::from_secs(10)) {
            return Some((told(found, lang), *found == Found::Waiting));
        }
    }
    *kept = Some((host.to_string(), Instant::now(), Found::Waiting));
    drop(kept);
    let name = host.to_string();
    let started = aside("ping", move || {
        let still = |name: &str| last().as_ref().is_some_and(|(of, _, found)| of == name && *found == Found::Waiting);
        std::thread::sleep(Duration::from_millis(600));
        if !still(&name) {
            return;
        }
        let found = ask(&name, || still(&name));
        let mut kept = last();
        if kept.as_ref().is_some_and(|(of, _, found)| *of == name && *found == Found::Waiting) {
            *kept = Some((name, Instant::now(), found));
        }
    });
    if !started {
        *last() = None;
        return None;
    }
    Some((told(&Found::Waiting, lang), true))
}

pub fn loading() -> bool {
    last().as_ref().is_some_and(|(_, _, found)| *found == Found::Waiting)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hosts() {
        assert_eq!([asked("핑"), asked("핑 google.com"), asked("ping https://a.b/c")], [Some("1.1.1.1"), Some("google.com"), Some("a.b")]);
        for text in ["핑 goo", "핑크", "ping pong", "핑 a..b", "핑 -"] {
            assert_eq!(asked(text), None, "{text}");
        }
    }

    #[test]
    fn this_pc_answers() {
        assert!(once(Ipv4Addr::LOCALHOST).is_some());
        assert_eq!(told(&Found::Times(Ipv4Addr::LOCALHOST, vec![Some(10), Some(20), None, Some(30)]), 0), "20 ms · 127.0.0.1 · 4번 중 3번 응답");
        assert_eq!(told(&Found::Times(Ipv4Addr::LOCALHOST, vec![None]), 0), "응답 없음 · 127.0.0.1");
    }
}
