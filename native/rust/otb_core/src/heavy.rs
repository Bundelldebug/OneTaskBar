//! "무거운 앱", "cpu 많이 쓰는 앱": which programs take the most memory or processor now. Measured on a worker when asked.

use crate::ffi::say;
use crate::files::aside;
use std::collections::HashMap;
use std::path::Path;
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::core::{Owned, PWSTR};
use windows::Win32::Foundation::FILETIME;
use windows::Win32::System::ProcessStatus::{K32EnumProcesses, K32GetProcessMemoryInfo, PROCESS_MEMORY_COUNTERS};
use windows::Win32::System::Threading::{
    GetActiveProcessorCount, GetProcessTimes, OpenProcess, QueryFullProcessImageNameW, ALL_PROCESSOR_GROUPS, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION,
};

const FRESH: Duration = Duration::from_secs(6);
const SHOWN: usize = 4;

#[derive(Default)]
struct Kept {
    measuring: bool,
    at: Option<Instant>,
    memory: Vec<(String, f64)>,    // bytes
    processor: Vec<(String, f64)>, // percent of the whole PC
}

static KEPT: Mutex<Kept> = Mutex::new(Kept { measuring: false, at: None, memory: Vec::new(), processor: Vec::new() });

fn kept() -> std::sync::MutexGuard<'static, Kept> {
    KEPT.lock().unwrap_or_else(|broken| broken.into_inner())
}

struct Program {
    name: String,
    memory: u64,
    used: u64, // 100 ns
}

/// By process and its start, so that a number used again is not taken for the same program.
fn look() -> HashMap<(u32, u64), Program> {
    let mut ids = vec![0u32; 4096];
    let mut size = 0;
    let mut found = HashMap::new();
    unsafe {
        if !K32EnumProcesses(ids.as_mut_ptr(), (ids.len() * 4) as u32, &mut size).as_bool() {
            return found;
        }
        for id in ids.into_iter().take(size as usize / 4).filter(|id| *id != 0) {
            let Ok(handle) = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, id) else { continue };
            let handle = Owned::new(handle);
            let mut path = [0u16; 1024];
            let mut length = path.len() as u32;
            if QueryFullProcessImageNameW(*handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut length).is_err() {
                continue;
            }
            let path = String::from_utf16_lossy(&path[..length as usize]);
            let Some(name) = Path::new(&path).file_stem().map(|name| name.to_string_lossy().into_owned()) else { continue };
            let mut memory = PROCESS_MEMORY_COUNTERS { cb: size_of::<PROCESS_MEMORY_COUNTERS>() as u32, ..Default::default() };
            _ = K32GetProcessMemoryInfo(*handle, &mut memory, memory.cb);
            let mut times = [FILETIME::default(); 4];
            let [made, ended, kernel, user] = &mut times;
            _ = GetProcessTimes(*handle, made, ended, kernel, user);
            let ticks = |time: &FILETIME| u64::from(time.dwHighDateTime) << 32 | u64::from(time.dwLowDateTime);
            found.insert((id, ticks(&times[0])), Program { name, memory: memory.PagefileUsage as u64, used: ticks(&times[2]) + ticks(&times[3]) });
        }
    }
    found
}

/// Every process of a program together, the largest first.
fn most(parts: impl Iterator<Item = (String, f64)>, least: f64) -> Vec<(String, f64)> {
    let mut together: HashMap<String, (String, f64)> = HashMap::new();
    for (name, amount) in parts {
        together.entry(name.to_lowercase()).or_insert((name, 0.)).1 += amount;
    }
    let mut all: Vec<_> = together.into_values().filter(|(_, amount)| *amount >= least).collect();
    all.sort_by(|a, b| b.1.total_cmp(&a.1).then_with(|| a.0.cmp(&b.0)));
    all.truncate(SHOWN);
    all
}

fn measure() -> (Vec<(String, f64)>, Vec<(String, f64)>) {
    let (before, began) = (look(), Instant::now());
    std::thread::sleep(Duration::from_millis(900));
    let (after, passed) = (look(), began.elapsed().as_secs_f64());
    let whole = passed * 1e7 * f64::from(unsafe { GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) }.max(1));
    let processor = most(after.iter().filter_map(|(key, now)| Some((now.name.clone(), now.used.saturating_sub(before.get(key)?.used) as f64 / whole * 100.))), 0.05);
    (most(after.into_values().map(|program| (program.name, program.memory as f64)), 1e6), processor)
}

fn asked(text: &str) -> Option<bool> {
    const MEMORY: [&str; 9] = ["무거운 앱", "무거운 프로그램", "메모리 많이 쓰는 앱", "메모리 많이 쓰는 프로그램", "heavy apps", "top memory", "重いアプリ", "占用内存", "内存占用"];
    const PROCESSOR: [&str; 7] = ["cpu 많이 쓰는 앱", "cpu 많이 쓰는 프로그램", "cpu 먹는 앱", "top cpu", "cpu を使うアプリ", "占用 cpu", "cpu 占用"];
    if MEMORY.contains(&text) { Some(false) } else { PROCESSOR.contains(&text).then_some(true) }
}

fn amount(bytes: f64) -> String {
    if bytes >= 1e9 { format!("{:.1} GB", bytes / 1024f64.powi(3)) } else { format!("{:.0} MB", bytes / 1024f64.powi(2)) }
}

/// The words, and whether they are still being measured.
pub fn answer(text: &str, lang: i32) -> Option<(String, bool)> {
    let processor = asked(text)?;
    let mut all = kept();
    if all.at.is_none_or(|at| at.elapsed() > FRESH) && !all.measuring {
        all.measuring = aside("heavy apps", || {
            let (memory, processor) = measure();
            *kept() = Kept { measuring: false, at: Some(Instant::now()), memory, processor };
        });
    }
    let waiting = all.measuring;
    if all.at.is_none() || waiting {
        return Some((say(lang, ["재는 중…", "Measuring…", "測定中…", "正在测量…"]).into(), waiting));
    }
    let parts: Vec<String> = if processor { all.processor.iter().map(|(name, part)| format!("{name} {part:.1}%")).collect() } else { all.memory.iter().map(|(name, bytes)| format!("{name} {}", amount(*bytes))).collect() };
    Some((if parts.is_empty() { say(lang, ["지금 바쁜 앱이 없습니다", "No app is busy now", "忙しいアプリはありません", "目前没有繁忙的应用"]).into() } else { parts.join(" · ") }, false))
}

pub fn loading() -> bool {
    kept().measuring
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn together_and_in_order() {
        let parts = [("a", 1.), ("B", 5.), ("A", 3.), ("c", 0.01), ("b", 1.)].map(|(name, amount)| (name.to_string(), amount));
        assert_eq!(most(parts.into_iter(), 0.05), [("B".to_string(), 6.), ("a".to_string(), 4.)]);
        assert_eq!((amount(2. * 1024f64.powi(3)), amount(300. * 1024. * 1024.)), ("2.0 GB".into(), "300 MB".into()));
        assert_eq!([asked("무거운 앱"), asked("top cpu"), asked("무거운")], [Some(false), Some(true), None]);
    }

    #[test]
    fn a_busy_program_is_found() {
        // This test keeps one processor busy meanwhile.
        let stop = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
        let busy = { let stop = stop.clone(); std::thread::spawn(move || while !stop.load(std::sync::atomic::Ordering::Relaxed) { core::hint::spin_loop() }) };
        let own = look().into_iter().find(|((id, _), _)| *id == std::process::id()).unwrap().1;
        let before = own.used;
        std::thread::sleep(Duration::from_millis(400));
        let own = look().into_iter().find(|((id, _), _)| *id == std::process::id()).unwrap().1;
        stop.store(true, std::sync::atomic::Ordering::Relaxed);
        busy.join().unwrap();
        assert!(own.used - before > 1_000_000 && own.memory > 100_000 && own.name.starts_with("otb_core"));
    }
}
