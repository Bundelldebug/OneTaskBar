//! "크롬 닫기": asks every window of an open app to close, as its own close button does; it may still ask to save.

use crate::ffi::{filled, say, string, wide};
use crate::files::aside;
use crate::layouts::open_handles;
use crate::search::{otb_search_matches, said_otherwise};
use crate::window_ops::app_process;
use std::collections::HashMap;
use std::sync::Mutex;
use windows::core::{Owned, PCWSTR, PWSTR};
use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
use windows::Win32::Storage::FileSystem::{GetFileVersionInfoSizeW, GetFileVersionInfoW, VerQueryValueW};
use windows::Win32::System::Threading::{GetCurrentProcessId, OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::WindowsAndMessaging::{GetWindowTextW, PostMessageW, WM_CLOSE};

/// The app's name in the question.
fn asked(text: &str) -> Option<&str> {
    let name = ["창 모두 닫기", "모두 닫기", "창 닫기", "닫기", "종료", "끄기", "を閉じる", "閉じる"].iter().find_map(|word| text.strip_suffix(word)).or_else(|| ["close ", "quit ", "关闭"].iter().find_map(|word| text.strip_prefix(word)))?.trim();
    (name.chars().count() >= 2).then_some(name)
}

fn path_of(window: HWND) -> Option<String> {
    let process = app_process(window);
    if process == 0 || process == unsafe { GetCurrentProcessId() } {
        return None;
    }
    let (mut path, mut size) = ([0u16; 1024], 1024u32);
    unsafe {
        let handle = Owned::new(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?);
        QueryFullProcessImageNameW(*handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut size).ok()?;
    }
    Some(filled(&path))
}

fn described(path: &str) -> Option<String> {
    let path = wide(path);
    unsafe {
        let size = GetFileVersionInfoSizeW(PCWSTR(path.as_ptr()), None);
        if size == 0 {
            return None;
        }
        let mut block = vec![0u32; size as usize / 4 + 1];
        GetFileVersionInfoW(PCWSTR(path.as_ptr()), None, size, block.as_mut_ptr() as *mut _).ok()?;
        let query = |key: &str| {
            let (mut found, mut length) = (core::ptr::null_mut(), 0u32);
            let key = wide(key);
            (VerQueryValueW(block.as_ptr() as *const _, PCWSTR(key.as_ptr()), &mut found, &mut length).as_bool() && !found.is_null() && length > 0).then_some((found, length))
        };
        let (table, _) = query("\\VarFileInfo\\Translation").filter(|(_, length)| *length >= 4)?;
        let pair = *(table as *const [u16; 2]);
        let (words, length) = query(&format!("\\StringFileInfo\\{:04x}{:04x}\\FileDescription", pair[0], pair[1]))?;
        let words = filled(core::slice::from_raw_parts(words as *const u16, length as usize)).trim().to_string();
        (!words.is_empty()).then_some(words)
    }
}

/// The name a program gives itself, else its file's. Read once from each file.
fn name_of(path: &str) -> String {
    static KNOWN: Mutex<Option<HashMap<String, String>>> = Mutex::new(None);
    let mut known = KNOWN.lock().unwrap_or_else(|broken| broken.into_inner());
    known.get_or_insert_default().entry(path.to_string()).or_insert_with(|| described(path).unwrap_or_else(|| stem(path).to_string())).clone()
}

fn stem(path: &str) -> &str {
    let file = path.rsplit('\\').next().unwrap_or(path);
    file.rsplit_once('.').map_or(file, |(name, _)| name)
}

/// How well a name fits what was asked: 2 the whole of it, 1 a part, 0 not at all.
fn fits(name: &str, file: &str, title: &str, query: &str) -> i32 {
    let same = |text: &str| text.to_lowercase() == query;
    if same(name) || same(file) || same(title) || said_otherwise(name, file).split(' ').any(|word| word == query) {
        return 2;
    }
    let (all, query): (Vec<u16>, Vec<u16>) = (format!("{name} {file} {}", said_otherwise(name, file)).encode_utf16().collect(), query.encode_utf16().collect());
    unsafe { otb_search_matches(all.as_ptr(), all.len(), query.as_ptr(), query.len()) }
}

/// The windows of each program that is open, with its path.
fn programs() -> Vec<(String, Vec<HWND>)> {
    let mut found: Vec<(String, Vec<HWND>)> = Vec::new();
    for window in open_handles() {
        let Some(path) = path_of(window) else { continue };
        match found.iter_mut().find(|(known, _)| known.eq_ignore_ascii_case(&path)) {
            Some((_, windows)) => windows.push(window),
            None => found.push((path, vec![window])),
        }
    }
    found
}

/// What the card says and the program's path, when such an app is open.
pub fn answer(text: &str, lang: i32) -> Option<(String, String)> {
    let query = asked(text)?;
    let mut best: Option<(i32, String, usize, String)> = None;
    for (path, windows) in programs() {
        let name = name_of(&path);
        let mut title = [0u16; 128];
        unsafe { GetWindowTextW(windows[0], &mut title) };
        let title = filled(&title);
        let fit = fits(&name, stem(&path), &title, query);
        // The one used last wins between equals.
        if fit > best.as_ref().map_or(0, |best| best.0) {
            // An app inside a frame of Windows is called by its title; its file has only a technical name.
            let shown = if name == stem(&path) && title.to_lowercase() == query { title } else { name };
            best = Some((fit, shown, windows.len(), path));
        }
    }
    let (_, name, count, path) = best?;
    let words = if count == 1 { say(lang, ["{n} 창 닫기", "Close {n}", "{n} を閉じる", "关闭 {n}"]) } else { say(lang, ["{n} 창 {c}개 닫기", "Close {c} windows of {n}", "{n} のウィンドウ {c} 個を閉じる", "关闭 {n} 的 {c} 个窗口"]) };
    Some((words.replace("{n}", &name).replace("{c}", &count.to_string()), path))
}

/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_close_app(path: *const u16, len: usize) {
    let path = string(path, len);
    aside("close app", move || {
        for (_, windows) in programs().into_iter().filter(|(known, _)| known.eq_ignore_ascii_case(&path)) {
            for window in windows {
                _ = unsafe { PostMessageW(Some(window), WM_CLOSE, WPARAM(0), LPARAM(0)) };
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names() {
        assert_eq!([asked("크롬 닫기"), asked("close chrome"), asked("닫기"), asked("a 닫기")], [Some("크롬"), Some("chrome"), None, None]);
        assert_eq!(fits("Google Chrome", "chrome", "새 탭", "크롬"), 2);
        assert_eq!(fits("Google Chrome", "chrome", "새 탭", "chrome"), 2);
        assert_eq!(fits("Google Chrome", "chrome", "새 탭", "google"), 1);
        assert_eq!(fits("CalculatorApp", "CalculatorApp", "계산기", "계산기"), 2);
        assert_eq!(fits("Google Chrome", "chrome", "블루투스 켜는 법", "블루투스"), 0);
        assert_eq!(described(r"C:\Windows\explorer.exe").is_some(), true);
    }
}
