//! A report about a fault that the user can look through and send by hand. It is a text file in the downloads folder;
//! nothing is sent. Names of windows, files, networks and notifications stay out: only lines that say how the app itself
//! fares are taken from the log, and the user's own name is taken out of those.

use crate::ffi::{filled, slice, string, OtbText};
use crate::file_lists::downloads;
use windows::core::{w, PCWSTR};
use windows::Win32::System::Registry::{RegGetValueW, HKEY_LOCAL_MACHINE, RRF_RT_REG_DWORD, RRF_RT_REG_SZ};
use windows::Win32::System::SystemInformation::{GetLocalTime, GlobalMemoryStatusEx, MEMORYSTATUSEX};

/// The parts of the log that tell of the app alone.
const TOLD: [&str; 11] = ["app", "guard", "crash", "stall", "recovery", "graphics", "takeover", "pacer", "startup", "background", "admin"];
const LINES: usize = 300;

/// The log's lines that may go into a report, the last ones.
fn chosen(log: &str, user: &str) -> Vec<String> {
    let mut lines: Vec<String> = log
        .lines()
        .rev()
        .filter(|line| {
            let kind = line.split_once('[').and_then(|(_, rest)| rest.split_once(']')).map_or("", |(kind, _)| kind);
            TOLD.contains(&kind) && !line.contains('@') && !line.contains("://")
        })
        .take(LINES)
        .map(|line| without(line, user))
        .collect();
    lines.reverse();
    lines
}

/// `line` without the user's name, whatever its case.
fn without(line: &str, user: &str) -> String {
    if user.chars().count() < 2 {
        return line.to_string();
    }
    let user_lower = user.to_lowercase();
    let lower = line.to_lowercase();
    if !lower.contains(&user_lower) {
        return line.to_string();
    }
    // Only splice byte ranges when every character keeps the same UTF-8 length under lowercasing.
    let same_lengths = line.chars().all(|c| {
        let mut l = c.to_lowercase();
        l.clone().count() == 1 && l.next().is_some_and(|lc| lc.len_utf8() == c.len_utf8())
    });
    if !same_lengths || lower.len() != line.len() {
        return String::from("(left out)");
    }
    let (mut clean, mut at) = (String::new(), 0);
    while let Some(found) = lower[at..].find(&user_lower) {
        clean += &line[at..at + found];
        clean += "<user>";
        at += found + user_lower.len();
    }
    clean + &line[at..]
}

fn words(name: PCWSTR) -> String {
    let mut buffer = [0u16; 128];
    let mut size = size_of_val(&buffer) as u32;
    let read = unsafe { RegGetValueW(HKEY_LOCAL_MACHINE, w!("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"), name, RRF_RT_REG_SZ, None, Some(buffer.as_mut_ptr() as *mut _), Some(&mut size)) };
    if read.is_ok() { filled(&buffer) } else { String::new() }
}

fn windows_build() -> String {
    let mut revision = 0u32;
    let mut size = 4;
    unsafe { _ = RegGetValueW(HKEY_LOCAL_MACHINE, w!("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"), w!("UBR"), RRF_RT_REG_DWORD, None, Some(&mut revision as *mut u32 as *mut _), Some(&mut size)) };
    format!("{} {}.{revision}", words(w!("DisplayVersion")), words(w!("CurrentBuild")))
}

/// Writes the report and gives its path, or nothing. `head`: what the app says about itself, in lines; `log`: its log.
///
/// # Safety
/// The pointers hold as many characters as they say.
#[no_mangle]
pub unsafe extern "C" fn otb_fault_report(head: *const u16, head_len: usize, log: *const u16, log_len: usize) -> OtbText {
    let Some(folder) = downloads() else { return OtbText::EMPTY };
    let now = GetLocalTime();
    let path = folder.join(format!("OneTaskBar-report-{:04}{:02}{:02}-{:02}{:02}{:02}.txt", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond));
    let log = std::fs::read(string(log, log_len)).map(|bytes| String::from_utf8_lossy(&bytes).into_owned()).unwrap_or_default();
    let user = std::env::var("USERNAME").unwrap_or_default();
    let mut memory = MEMORYSTATUSEX { dwLength: size_of::<MEMORYSTATUSEX>() as u32, ..Default::default() };
    let _ = GlobalMemoryStatusEx(&mut memory);
    let mut text = without(&String::from_utf16_lossy(slice(head, head_len)), &user);
    text += &format!("\r\nWindows {}\r\nMemory {} GB, {} % in use\r\n\r\n", windows_build(), (memory.ullTotalPhys + (1 << 29)) >> 30, memory.dwMemoryLoad);
    text += &chosen(&log, &user).join("\r\n");
    text += "\r\n";
    // With a mark, so that every editor reads it as UTF-8.
    match std::fs::write(&path, format!("\u{feff}{text}")) {
        Ok(()) => OtbText::wide(path.to_string_lossy().encode_utf16().collect()),
        Err(_) => OtbText::EMPTY,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_the_apps_own_lines() {
        let log = "t [app] start\nt [dock-order] Secret plan|Mail\nt [media] a song\nt [crash] 0xc0000005 at C:\\Users\\Anna\\x\nt [app] a@b\nt [stall] 300 ms\nplain";
        assert_eq!(chosen(log, "anna"), ["t [app] start", "t [crash] 0xc0000005 at C:\\Users\\<user>\\x", "t [stall] 300 ms"]);
    }

    /// What a real log would tell: OTB_LOG=<file> cargo test real_log -- --ignored --nocapture
    #[test]
    #[ignore]
    fn real_log() {
        let log = String::from_utf8_lossy(&std::fs::read(std::env::var("OTB_LOG").unwrap()).unwrap()).into_owned();
        println!("{}\nWindows {}", chosen(&log, &std::env::var("USERNAME").unwrap()).join("\n"), windows_build());
    }

    #[test]
    fn the_name_goes_everywhere() {
        assert_eq!(without("C:\\Users\\KIM\\a kim", "Kim"), "C:\\Users\\<user>\\a <user>");
        assert_eq!(without("abc", ""), "abc");
    }

    #[test]
    fn handles_unicode_case_fold_safely() {
        // Turkish dotted I (İ, 2 bytes) lowers to i + combining dot (3 bytes).
        assert_eq!(without("İ file alice", "alice"), "(left out)");
        assert_eq!(without("İ file other", "alice"), "İ file other");
    }
}
