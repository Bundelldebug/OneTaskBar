//! "창 배치 저장", "창 배치 복원 업무": where every window is, kept under a name and put back later.

use crate::dates::written;
use crate::ffi::{filled, say, slice, string, OtbText};
use crate::files::aside;
use crate::pick::tell;
use crate::window_ops::app_process;
use serde_json::{json, Map, Value};
use std::path::Path;
use windows::core::{Owned, BOOL, PWSTR};
use windows::Win32::Foundation::{HANDLE, HWND, LPARAM, POINT, RECT, SYSTEMTIME};
use windows::Win32::Graphics::Dwm::{DwmGetWindowAttribute, DWMWA_CLOAKED};
use windows::Win32::Graphics::Gdi::{EnumDisplayMonitors, GetMonitorInfoW, HDC, HMONITOR, MONITORINFO};
use windows::Win32::System::SystemInformation::GetLocalTime;
use windows::Win32::System::Threading::{GetCurrentProcessId, OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::WindowsAndMessaging::{
    EnumWindows, GetClassNameW, GetCursorPos, GetWindow, GetWindowLongPtrW, GetWindowPlacement, GetWindowRect, GetWindowTextW, IsHungAppWindow, IsIconic, IsWindowVisible, IsZoomed, SetWindowPlacement,
    SetWindowPos, ShowWindow, SystemParametersInfoW, GWL_EXSTYLE, GW_OWNER, HWND_TOP, SPI_GETWORKAREA, SWP_NOACTIVATE, SW_MAXIMIZE, SW_SHOWMINNOACTIVE, SW_SHOWNOACTIVATE, WINDOWPLACEMENT, WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW,
};

/// How many names are kept; the oldest goes first.
const MOST: usize = 12;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Task {
    Save,
    Restore,
}

#[derive(Clone, PartialEq, Debug)]
pub(crate) struct Place {
    pub(crate) program: String,
    class: String,
    /// Tells an app's windows apart. The title itself is not kept.
    title: String,
    /// 0 a window, 1 maximized, 2 on the taskbar.
    pub(crate) state: i64,
    pub(crate) rect: [i32; 4],
}

pub(crate) struct Open {
    pub(crate) handle: HWND,
    pub(crate) place: Place,
}

/// "창 배치 저장 업무": the task and the name, as it was typed.
pub fn asked(text: &str, typed: &str) -> Option<(Task, String)> {
    const SAID: [(Task, &str); 2] = [
        (Task::Save, "창 배치 저장|창배치 저장|창 위치 저장|save window layout|save windows|ウィンドウ配置を保存|保存窗口布局"),
        (Task::Restore, "창 배치 복원|창배치 복원|창 위치 복원|창 배치 불러오기|restore window layout|restore windows|ウィンドウ配置を復元|恢复窗口布局"),
    ];
    let (task, word) = SAID.iter().find_map(|(task, words)| words.split('|').find(|word| text.strip_prefix(word).is_some_and(|rest| rest.is_empty() || rest.starts_with(' '))).map(|word| (*task, word)))?;
    let name: String = typed.trim().chars().skip(word.chars().count()).collect();
    let name = name.trim();
    (name.chars().count() <= 24).then(|| (task, name.to_string()))
}

fn mark(title: &str) -> String {
    let hash = title.bytes().fold(0xcbf29ce484222325u64, |hash, byte| (hash ^ u64::from(byte)).wrapping_mul(0x100000001b3));
    format!("{hash:016x}")
}

pub(crate) fn program_of(window: HWND) -> Option<String> {
    let process = app_process(window);
    if process == 0 || process == unsafe { GetCurrentProcessId() } {
        return None;
    }
    unsafe {
        let handle: Owned<HANDLE> = Owned::new(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?);
        let (mut path, mut size) = ([0u16; 1024], 1024u32);
        QueryFullProcessImageNameW(*handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut size).ok()?;
        // Without its folder: an update moves many programs to another one.
        Some(filled(&path).rsplit('\\').next()?.to_lowercase())
    }
}

unsafe extern "system" fn each(window: HWND, into: LPARAM) -> BOOL {
    if let Some(open) = read(window) {
        (*(into.0 as *mut Vec<Open>)).push(open);
    }
    true.into()
}

/// An app's own window on this desktop; none for tool windows, the desktop, this app and what cannot be asked.
fn read(window: HWND) -> Option<Open> {
    unsafe {
        let style = GetWindowLongPtrW(window, GWL_EXSTYLE) as u32;
        if !IsWindowVisible(window).as_bool() || style & (WS_EX_TOOLWINDOW.0 | WS_EX_NOACTIVATE.0) != 0 || GetWindow(window, GW_OWNER).is_ok_and(|owner| !owner.is_invalid()) || IsHungAppWindow(window).as_bool() {
            return None;
        }
        let mut cloaked = 0u32;
        if DwmGetWindowAttribute(window, DWMWA_CLOAKED, &mut cloaked as *mut _ as *mut _, 4).is_ok() && cloaked != 0 {
            return None;
        }
        let (mut title, mut class) = ([0u16; 512], [0u16; 256]);
        if GetWindowTextW(window, &mut title) == 0 || GetClassNameW(window, &mut class) == 0 {
            return None;
        }
        let class = filled(&class);
        if ["Progman", "WorkerW", "Shell_TrayWnd"].contains(&class.as_str()) {
            return None;
        }
        let mut rect = RECT::default();
        let state = if IsIconic(window).as_bool() { 2 } else { i64::from(IsZoomed(window).as_bool()) };
        if state == 0 {
            // The place seen, also of a window snapped to a side.
            GetWindowRect(window, &mut rect).ok()?;
        } else {
            let mut placement = WINDOWPLACEMENT { length: size_of::<WINDOWPLACEMENT>() as u32, ..Default::default() };
            GetWindowPlacement(window, &mut placement).ok()?;
            rect = placement.rcNormalPosition;
        }
        let program = program_of(window)?;
        Some(Open { handle: window, place: Place { program, class, title: mark(&filled(&title)), state, rect: [rect.left, rect.top, rect.right, rect.bottom] } })
    }
}

/// From the top one down.
pub(crate) fn open_windows() -> Vec<Open> {
    let mut found = Vec::new();
    let _ = unsafe { EnumWindows(Some(each), LPARAM(&mut found as *mut _ as isize)) };
    found
}

/// The same, only the windows.
pub fn open_handles() -> Vec<HWND> {
    open_windows().into_iter().map(|open| open.handle).collect()
}

/// Which open window goes to which kept place: the same title first, then the same kind of window of the same program.
pub(crate) fn matched(kept: &[Place], open: &[Place]) -> Vec<(usize, usize)> {
    let mut pairs: Vec<(usize, usize)> = Vec::new();
    for exact in [true, false] {
        for (k, place) in kept.iter().enumerate() {
            if pairs.iter().any(|pair| pair.0 == k) {
                continue;
            }
            let found = open.iter().enumerate().find(|(o, window)| {
                !pairs.iter().any(|pair| pair.1 == *o) && window.program == place.program && window.class == place.class && (!exact || window.title == place.title)
            });
            if let Some((o, _)) = found {
                pairs.push((k, o));
            }
        }
    }
    pairs.sort_unstable();
    pairs
}

pub(crate) fn put(window: HWND, place: &Place) {
    let [left, top, right, bottom] = place.rect;
    let rect = RECT { left, top, right, bottom };
    unsafe {
        if place.state != 0 {
            let show = if place.state == 1 { SW_MAXIMIZE } else { SW_SHOWMINNOACTIVE };
            let already = if place.state == 1 { IsZoomed(window) } else { IsIconic(window) };
            let mut placement = WINDOWPLACEMENT { length: size_of::<WINDOWPLACEMENT>() as u32, ..Default::default() };
            if GetWindowPlacement(window, &mut placement).is_ok() && already.as_bool() && placement.rcNormalPosition == rect {
                return;
            }
            // Its own place decides which screen it is maximized on.
            placement.rcNormalPosition = rect;
            placement.showCmd = show.0 as u32;
            let _ = SetWindowPlacement(window, &placement);
            return;
        }
        if IsIconic(window).as_bool() || IsZoomed(window).as_bool() {
            let _ = ShowWindow(window, SW_SHOWNOACTIVATE);
        }
        // Again when a screen with another scale made the window resize itself on the way.
        for _ in 0..2 {
            let _ = SetWindowPos(window, Some(HWND_TOP), left, top, right - left, bottom - top, SWP_NOACTIVATE);
            let mut now = RECT::default();
            if GetWindowRect(window, &mut now).is_ok() && now == rect {
                break;
            }
        }
    }
}

// ---- the file ----

pub(crate) fn to_json(places: &[Place], at: &SYSTEMTIME) -> Value {
    let rows: Vec<Value> = places.iter().map(|p| json!({"program": p.program, "class": p.class, "title": p.title, "state": p.state, "rect": p.rect})).collect();
    json!({"saved": [at.wYear, at.wMonth, at.wDay, at.wHour, at.wMinute], "windows": rows})
}

pub(crate) fn from_json(value: &Value) -> Vec<Place> {
    let row = |row: &Value| {
        let text = |key: &str| row[key].as_str().map(str::to_string);
        let rect: Vec<i32> = row["rect"].as_array()?.iter().filter_map(|n| n.as_i64().and_then(|n| i32::try_from(n).ok())).collect();
        let rect: [i32; 4] = rect.try_into().ok()?;
        (rect[2] > rect[0] && rect[3] > rect[1]).then_some(())?;
        Some(Place { program: text("program")?, class: text("class")?, title: text("title")?, state: row["state"].as_i64()?, rect })
    };
    value["windows"].as_array().map(|rows| rows.iter().filter_map(row).collect()).unwrap_or_default()
}

pub(crate) fn load(path: &Path) -> Map<String, Value> {
    std::fs::read(path).ok().and_then(|bytes| serde_json::from_slice(&bytes).ok()).unwrap_or_default()
}

fn stamp(value: &Value) -> Vec<u64> {
    value["saved"].as_array().map(|parts| parts.iter().filter_map(Value::as_u64).collect()).unwrap_or_default()
}

fn store(path: &Path, name: &str, layout: Value) -> bool {
    let mut all = load(path);
    all.insert(name.into(), layout);
    while all.len() > MOST {
        let Some(oldest) = all.iter().filter(|(kept, _)| *kept != name).min_by_key(|(_, value)| stamp(value)).map(|(kept, _)| kept.clone()) else { break };
        all.remove(&oldest);
    }
    let whole = path.with_extension("tmp");
    std::fs::write(&whole, Value::Object(all).to_string()).and_then(|_| std::fs::rename(&whole, path)).is_ok()
}

/// The last word on a name: without one, the unnamed layout, else the newest.
fn chosen<'a>(all: &'a Map<String, Value>, name: &str) -> Option<(&'a String, &'a Value)> {
    all.get_key_value(name).or_else(|| if name.is_empty() { all.iter().max_by_key(|(_, value)| stamp(value)) } else { None })
}

fn when(value: &Value, lang: i32) -> String {
    let stamp = stamp(value);
    let [year, month, day, hour, minute] = stamp[..] else { return String::new() };
    let time = SYSTEMTIME { wYear: year as u16, wMonth: month as u16, wDay: day as u16, ..Default::default() };
    format!("{} {hour}:{minute:02}", written(&time, lang, say(lang, ["M월 d일", "MMM d", "M月d日", "M月d日"])))
}

/// What the card says; empty when there is nothing to do.
///
/// # Safety
/// `path` and `name` hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_layout_words(path: *const u16, path_len: usize, name: *const u16, name_len: usize, task: i32, lang: i32) -> OtbText {
    let (path, name) = (string(path, path_len), string(name, name_len));
    let after = if name.is_empty() { String::new() } else { format!(" · {name}") };
    if task == Task::Save as i32 {
        return format!("{}{after}", say(lang, ["지금 창 배치 저장", "Save the window layout", "今のウィンドウ配置を保存", "保存当前窗口布局"])).into();
    }
    let all = load(Path::new(&path));
    match chosen(&all, &name) {
        Some((kept, layout)) => {
            let count = from_json(layout).len();
            let count = say(lang, ["창 {}개", "{} windows", "ウィンドウ {} 個", "{} 个窗口"]).replace("{}", &count.to_string());
            let named = if kept.is_empty() { String::new() } else { format!("{kept} · ") };
            format!("{named}{count} · {}", when(layout, lang)).into()
        }
        None => format!("{}{after}", say(lang, ["저장된 창 배치가 없습니다", "No saved window layout", "保存された配置がありません", "没有已保存的布局"])).into(),
    }
}

/// Keeps where the windows are now. How many; -1 when the file could not be written.
///
/// # Safety
/// `path` and `name` hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_layout_save(path: *const u16, path_len: usize, name: *const u16, name_len: usize) -> i32 {
    let places: Vec<Place> = open_windows().into_iter().map(|open| open.place).collect();
    if store(Path::new(&string(path, path_len)), &string(name, name_len), to_json(&places, &GetLocalTime())) { places.len() as i32 } else { -1 }
}

/// Puts the windows back that are still open, on a thread of its own: other programs answer in their own time.
///
/// # Safety
/// `path` and `name` hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_layout_restore(path: *const u16, path_len: usize, name: *const u16, name_len: usize) {
    let (path, name) = (string(path, path_len), string(name, name_len));
    aside("window layout", move || {
        let all = load(Path::new(&path));
        let Some((_, layout)) = chosen(&all, &name) else { return };
        let (kept, open) = (from_json(layout), open_windows());
        let now: Vec<Place> = open.iter().map(|open| open.place.clone()).collect();
        // The lowest first, so that the one on top ends there.
        for (k, o) in matched(&kept, &now).into_iter().rev() {
            put(open[o].handle, &kept[k]);
        }
    });
}

/// The part of a window one can take hold of is on none of the screens.
fn lost(rect: &RECT, screens: &[RECT]) -> bool {
    let bar = RECT { left: rect.left + 40, right: (rect.right - 40).max(rect.left + 41), top: rect.top, bottom: rect.top + 32 };
    !screens.iter().any(|screen| {
        let (wide, high) = (bar.right.min(screen.right) - bar.left.max(screen.left), bar.bottom.min(screen.bottom) - bar.top.max(screen.top));
        wide >= 60.min(bar.right - bar.left) && high >= 12
    })
}

unsafe extern "system" fn screen(monitor: HMONITOR, _: HDC, _: *mut RECT, into: LPARAM) -> BOOL {
    let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    if GetMonitorInfoW(monitor, &mut info).as_bool() {
        (*(into.0 as *mut Vec<RECT>)).push(info.rcWork);
    }
    true.into()
}

/// Brings the windows that lie beside the screens back onto the main one, one below the other.
fn gather(open: Vec<Open>) -> usize {
    let mut screens: Vec<RECT> = Vec::new();
    let _ = unsafe { EnumDisplayMonitors(None, None, Some(screen), LPARAM(&mut screens as *mut _ as isize)) };
    let mut work = RECT::default();
    if screens.is_empty() || unsafe { SystemParametersInfoW(SPI_GETWORKAREA, 0, Some(&mut work as *mut _ as *mut _), Default::default()) }.is_err() {
        return 0;
    }
    let mut moved = 0;
    for Open { handle, mut place } in open {
        let [left, top, right, bottom] = place.rect;
        // One that fills a screen or is on the taskbar comes back on a screen by itself.
        if place.state != 0 || !lost(&RECT { left, top, right, bottom }, &screens) {
            continue;
        }
        let (width, height) = ((right - left).min(work.right - work.left), (bottom - top).min(work.bottom - work.top));
        let step = 48 + 36 * (moved % 8);
        let (x, y) = ((work.left + step).min(work.right - width), (work.top + step).min(work.bottom - height));
        place.rect = [x, y, x + width, y + height];
        put(handle, &place);
        moved += 1;
    }
    moved as usize
}

fn told(count: usize, lang: i32) -> String {
    if count == 0 {
        return say(lang, ["화면 밖에 있는 창이 없습니다", "No window is off the screen", "画面の外にあるウィンドウはありません", "没有屏幕外的窗口"]).into();
    }
    say(lang, ["화면 밖에 있던 창 {}개를 가져왔습니다", "Brought back {} windows", "画面の外のウィンドウ {} 個を戻しました", "已找回 {} 个屏幕外的窗口"]).replace("{}", &count.to_string())
}

#[no_mangle]
pub extern "C" fn otb_windows_gather(lang: i32) {
    aside("gather windows", move || {
        let words = told(gather(open_windows()), lang);
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        tell(&words, None, near, 2200);
    });
}

/// For the checks: only this window of the caller's own.
///
/// # Safety
/// `window` is a window.
#[no_mangle]
pub unsafe extern "C" fn otb_gather_probe(window: *mut core::ffi::c_void) -> bool {
    let mut at = RECT::default();
    if GetWindowRect(HWND(window), &mut at).is_err() {
        return false;
    }
    let place = Place { program: String::new(), class: String::new(), title: String::new(), state: 0, rect: [at.left, at.top, at.right, at.bottom] };
    gather(vec![Open { handle: HWND(window), place }]) == 1
}

/// For the checks: puts these windows of the caller's own process where the layout `name` says. Nothing else is moved.
///
/// # Safety
/// `windows` holds `count` handles and `rects` four numbers for each.
#[no_mangle]
pub unsafe extern "C" fn otb_layout_probe(windows: *const *mut core::ffi::c_void, count: usize, rects: *const i32) {
    for (window, rect) in slice(windows, count).iter().zip(slice(rects, count * 4).chunks_exact(4)) {
        let place = Place { program: String::new(), class: String::new(), title: String::new(), state: 0, rect: [rect[0], rect[1], rect[2], rect[3]] };
        put(HWND(*window), &place);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn place(program: &str, title: &str, left: i32) -> Place {
        Place { program: program.into(), class: "W".into(), title: mark(title), state: 0, rect: [left, 0, left + 100, 100] }
    }

    #[test]
    fn names() {
        assert_eq!(asked("창 배치 저장", "창 배치 저장"), Some((Task::Save, String::new())));
        assert_eq!(asked("창 배치 복원 work a", "창 배치 복원 Work A"), Some((Task::Restore, "Work A".into())));
        assert_eq!(asked("save window layout", "Save window layout"), Some((Task::Save, String::new())));
        assert!(asked("창 배치", "창 배치").is_none() && asked("창 배치 저장소", "창 배치 저장소").is_none());
    }

    #[test]
    fn off_the_screens() {
        let at = |left, top| RECT { left, top, right: left + 400, bottom: top + 300 };
        let screens = [RECT { left: 0, top: 0, right: 1920, bottom: 1040 }, RECT { left: 1920, top: 0, right: 3840, bottom: 1080 }];
        assert!(!lost(&at(10, 10), &screens) && !lost(&at(1800, 20), &screens) && !lost(&at(-300, 0), &screens) && !lost(&at(-8, -8), &screens));
        assert!(lost(&at(-2000, 100), &screens) && lost(&at(100, 1075), &screens[..1]) && lost(&at(100, -200), &screens) && lost(&at(5000, 5000), &screens));
        assert_eq!(told(2, 0), "화면 밖에 있던 창 2개를 가져왔습니다");
    }

    #[test]
    fn titles_before_kinds() {
        let kept = [place("a.exe", "one", 0), place("a.exe", "two", 200), place("b.exe", "x", 400)];
        let open = [place("a.exe", "new", 1), place("a.exe", "one", 2), place("c.exe", "x", 3)];
        assert_eq!(matched(&kept, &open), [(0, 1), (1, 0)]);
        assert!(matched(&kept, &[]).is_empty());
    }

    #[test]
    fn kept_and_read_back() {
        let path = std::env::temp_dir().join(format!("otb-layouts-{}.json", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let places = vec![place("a.exe", "one", -1500), place("b.exe", "two", 30)];
        for n in 0..15u16 {
            let at = SYSTEMTIME { wYear: 2026, wMonth: 12, wDay: 1 + n, wHour: 9, wMinute: 5, ..Default::default() };
            assert!(store(&path, &format!("n{n}"), to_json(&places, &at)));
        }
        let all = load(&path);
        assert_eq!(all.len(), MOST);
        assert!(!all.contains_key("n0") && all.contains_key("n14"));
        let (name, newest) = chosen(&all, "").unwrap();
        assert_eq!((name.as_str(), from_json(newest)), ("n14", places));
        assert!(chosen(&all, "none").is_none());
        assert_eq!(when(newest, 0), "12월 15일 9:05");
        std::fs::write(&path, "broken").unwrap();
        assert!(load(&path).is_empty());
        let _ = std::fs::remove_file(&path);
    }

    #[test]
    fn this_pc_can_be_read() {
        // Whatever is open: nothing of this process, and every row has its program.
        assert!(open_windows().iter().all(|open| !open.place.program.is_empty()));
    }
}
