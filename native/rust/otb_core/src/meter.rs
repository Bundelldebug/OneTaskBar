//! The status capsule's CPU, memory and network readings.

use crate::ffi::{say, string, OtbText};
use std::sync::{Mutex, MutexGuard, PoisonError};
use windows::Win32::Foundation::FILETIME;
use windows::Win32::NetworkManagement::IpHelper::{GetBestInterface, GetIfEntry2, MIB_IF_ROW2};
use windows::Win32::System::SystemInformation::{GetTickCount64, GlobalMemoryStatusEx, MEMORYSTATUSEX};
use windows::Win32::System::Threading::GetSystemTimes;

struct Meter {
    cpu: i32,
    memory: i32,
    down: String,
    up: String,
    version: i32,
    sampled: u64,
    idle: u64,
    total: u64,
    net_at: u64,
    received: u64,
    sent: u64,
    link: u32,
}

static METER: Mutex<Meter> = Mutex::new(Meter {
    cpu: -1, memory: -1, down: String::new(), up: String::new(), version: 0, sampled: 0, idle: 0, total: 0, net_at: 0, received: 0, sent: 0, link: 0,
});

fn meter() -> MutexGuard<'static, Meter> {
    METER.lock().unwrap_or_else(PoisonError::into_inner)
}

fn ticks(time: FILETIME) -> u64 {
    u64::from(time.dwHighDateTime) << 32 | u64::from(time.dwLowDateTime)
}

fn usage(idle: u64, total: u64) -> i32 {
    if total == 0 { 0 } else { (100.5 - idle.min(total) as f64 * 100. / total as f64) as i32 }
}

/// Bytes a second in at most four characters: 0, 12K, 1.2M, 34M.
fn rate(bytes: f64) -> String {
    let (kilo, mega, giga) = (bytes / 1024., bytes / 1048576., bytes / 1073741824.);
    let tenths = |value: f64| (value.max(1.) * 10.).floor() / 10.;
    match () {
        _ if kilo < 1. => "0".into(),
        _ if kilo < 1000. => format!("{}K", kilo as i64),
        _ if mega < 10. => format!("{:.1}M", tenths(mega)),
        _ if mega < 1000. => format!("{}M", mega as i64),
        _ => format!("{:.1}G", tenths(giga)),
    }
}

fn memory() -> Option<MEMORYSTATUSEX> {
    let mut state = MEMORYSTATUSEX { dwLength: size_of::<MEMORYSTATUSEX>() as u32, ..Default::default() };
    unsafe { GlobalMemoryStatusEx(&mut state) }.is_ok().then_some(state)
}

impl Meter {
    /// The connection the internet is reached through; asking for the route sends nothing.
    fn sample_network(&mut self, now: u64) {
        let mut row = MIB_IF_ROW2::default();
        let read = unsafe { GetBestInterface(0x0808_0808, &mut row.InterfaceIndex) == 0 && row.InterfaceIndex != 0 && GetIfEntry2(&mut row).is_ok() };
        if !read {
            self.link = 0;
            (self.down, self.up) = ("–".into(), "–".into());
            return;
        }
        if row.InterfaceIndex == self.link && now > self.net_at && row.InOctets >= self.received && row.OutOctets >= self.sent {
            let seconds = (now - self.net_at) as f64 / 1000.;
            self.down = rate((row.InOctets - self.received) as f64 / seconds);
            self.up = rate((row.OutOctets - self.sent) as f64 / seconds);
        }
        (self.link, self.received, self.sent, self.net_at) = (row.InterfaceIndex, row.InOctets, row.OutOctets, now);
    }

    fn sample(&mut self) {
        let before = (self.cpu, self.memory, self.down.clone(), self.up.clone());
        self.sample_network(self.sampled);
        let (mut idle, mut kernel, mut user) = (FILETIME::default(), FILETIME::default(), FILETIME::default());
        if unsafe { GetSystemTimes(Some(&mut idle), Some(&mut kernel), Some(&mut user)) }.is_ok() {
            let (idle, total) = (ticks(idle), ticks(kernel) + ticks(user)); // the kernel's time holds the idle time
            if self.total != 0 && total > self.total {
                self.cpu = usage(idle.saturating_sub(self.idle), total - self.total);
            }
            (self.idle, self.total) = (idle, total);
        }
        if let Some(state) = memory() {
            self.memory = state.dwMemoryLoad as i32;
        }
        self.version += (before != (self.cpu, self.memory, self.down.clone(), self.up.clone())) as i32;
    }
}

/// Reads all again when the last reading is a second old (several docks ask at about the same time); the answer changes
/// when a number does.
#[no_mangle]
pub extern "C" fn otb_meter_sample() -> i32 {
    let now = unsafe { GetTickCount64() };
    let mut meter = meter();
    if meter.sampled == 0 || now >= meter.sampled + 900 {
        meter.sampled = now;
        meter.sample();
    }
    meter.version
}

/// What the capsule shows for "cpu" and "memory" (the number, "–" before the first) or "network" (down, then up on a
/// second line); `high` is set from 90 % on.
///
/// # Safety
/// `key` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_meter_text(key: *const u16, len: usize, high: *mut bool) -> OtbText {
    let meter = meter();
    let value = match string(key, len).as_str() {
        "cpu" => meter.cpu,
        "memory" => meter.memory,
        "network" => {
            let shown = |text: &str| if text.is_empty() { "–".to_string() } else { text.to_string() };
            return format!("{}\n{}", shown(&meter.down), shown(&meter.up)).into();
        }
        _ => return OtbText::EMPTY,
    };
    if let Some(high) = high.as_mut() {
        *high = value >= 90;
    }
    if value < 0 { "–".into() } else { value.to_string().into() }
}

/// The reading in words, for its tooltip.
///
/// # Safety
/// `key` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_meter_words(key: *const u16, len: usize, lang: i32) -> OtbText {
    let meter = meter();
    match string(key, len).as_str() {
        "cpu" if meter.cpu >= 0 => format!("{}{}%", say(lang, ["CPU 사용량 ", "CPU use ", "CPU 使用率 ", "CPU 使用率 "]), meter.cpu).into(),
        "network" => {
            let each = say(lang, ["/초", "/s", "/秒", "/秒"]);
            let (down, up) = (say(lang, ["받기 ", "Down ", "受信 ", "下载 "]), say(lang, ["보내기 ", "Up ", "送信 ", "上传 "]));
            format!("{down}{}{each}\n{up}{}{each}", meter.down, meter.up).into()
        }
        "memory" => memory().map_or(OtbText::EMPTY, |state| {
            let giga = |bytes: u64| bytes as f64 / 1073741824.;
            let name = say(lang, ["메모리 ", "Memory ", "メモリ ", "内存 "]);
            format!("{name}{:.1} / {:.1} GB ({}%)", giga(state.ullTotalPhys - state.ullAvailPhys), giga(state.ullTotalPhys), state.dwMemoryLoad).into()
        }),
        _ => OtbText::EMPTY,
    }
}

/// A check's own readings instead of the PC's, for a minute.
#[no_mangle]
pub extern "C" fn otb_meter_probe(cpu: i32, memory: i32, down: f64, up: f64) {
    let mut meter = meter();
    (meter.cpu, meter.memory, meter.down, meter.up) = (cpu, memory, rate(down), rate(up));
    meter.sampled = unsafe { GetTickCount64() } + 60_000;
    meter.version += 1;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rates_stay_short() {
        const K: f64 = 1024.;
        const M: f64 = K * K;
        for (bytes, wanted) in [(300., "0"), (12. * K, "12K"), (999.9 * K, "999K"), (1010. * K, "1.0M"), (1.25 * M, "1.2M"), (99.9 * M, "99M"), (1005. * M, "1.0G")] {
            assert_eq!(rate(bytes), wanted);
        }
    }

    #[test]
    fn usage_is_a_percentage() {
        assert_eq!((usage(0, 0), usage(0, 100), usage(100, 100), usage(500, 100), usage(25, 100)), (0, 100, 0, 0, 75));
    }

    #[test]
    fn this_pc_is_read() {
        otb_meter_sample();
        assert!((1..=100).contains(&meter().memory));
    }
}
