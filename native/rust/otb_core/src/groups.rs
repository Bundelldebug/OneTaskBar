//! Apps kept together on the dock ("업무", "게임"): they start with one press and their windows go where they were when
//! the group was made.

use crate::ffi::{say, slice, string, OtbText};
use crate::files::aside;
use crate::layouts::{from_json, load, matched, open_windows, program_of, put, to_json, Place};
use serde_json::{json, Map, Value};
use std::path::Path;
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Duration;
use windows::Win32::Foundation::{HWND, RECT};
use windows::Win32::System::SystemInformation::GetLocalTime;
use windows::Win32::UI::WindowsAndMessaging::{GetWindowRect, IsIconic, IsWindow, IsZoomed};

const MOST_APPS: usize = 24;
/// How long a started app may take to show its window.
const WAIT: Duration = Duration::from_secs(40);
const LOOK: Duration = Duration::from_millis(500);

/// Between the fields of an app; zero ends the app.
const FIELD: char = '\u{1f}';

/// name, app id, target, executable, program (the file name its windows belong to)
const FIELDS: [&str; 5] = ["name", "appId", "target", "executable", "program"];
type App = [String; 5];

fn apps_from(text: &str) -> Vec<App> {
    let mut found: Vec<App> = Vec::new();
    for row in text.split('\0').filter(|row| !row.is_empty()) {
        let mut parts = row.split(FIELD).map(str::to_string);
        let app: App = std::array::from_fn(|_| parts.next().unwrap_or_default());
        // Two windows of one app are one app.
        let same = |other: &App| other[1].eq_ignore_ascii_case(&app[1]) && other[2].eq_ignore_ascii_case(&app[2]) && other[3].eq_ignore_ascii_case(&app[3]);
        if app[1..4].iter().any(|part| !part.is_empty()) && !found.iter().any(same) {
            found.push(app);
        }
    }
    found.truncate(MOST_APPS);
    found
}

fn apps_of(group: &Value) -> Vec<App> {
    let row = |row: &Value| -> App { std::array::from_fn(|i| row[FIELDS[i]].as_str().unwrap_or_default().to_string()) };
    group["apps"].as_array().map(|rows| rows.iter().map(row).collect()).unwrap_or_default()
}

fn told(apps: &[App]) -> String {
    apps.iter().map(|app| app.join(&FIELD.to_string()) + "\0").collect()
}

fn write(path: &Path, all: Map<String, Value>) -> bool {
    let whole = path.with_extension("tmp");
    std::fs::write(&whole, Value::Object(all).to_string()).and_then(|_| std::fs::rename(&whole, path)).is_ok()
}

/// The apps none of whose windows is open.
fn missing(apps: &[App], open: &[Place]) -> Vec<App> {
    apps.iter().filter(|app| app[4].is_empty() || !open.iter().any(|window| window.program == app[4])).cloned().collect()
}

/// "묶음 3": the first number that is free.
fn next_name(all: &Map<String, Value>, lang: i32) -> String {
    let word = say(lang, ["앱 묶음", "App group", "アプリグループ", "应用组"]);
    (1..).map(|n| format!("{word} {n}")).find(|name| !all.values().any(|group| group["name"] == name.as_str())).unwrap_or_default()
}

fn save(path: &Path, id: &str, apps: Vec<App>, places: &[Place], lang: i32) -> Option<String> {
    let mut all = load(path);
    let id = if id.is_empty() { (1..).map(|n: u32| format!("g{n}")).find(|id| !all.contains_key(id))? } else { id.to_string() };
    let name = all.get(&id).and_then(|group| group["name"].as_str()).map(str::to_string).unwrap_or_else(|| next_name(&all, lang));
    // Only the windows of its own apps have a place in it.
    let own: Vec<Place> = places.iter().filter(|place| apps.iter().any(|app| app[4] == place.program)).cloned().collect();
    let mut group = to_json(&own, unsafe { &GetLocalTime() });
    group["name"] = name.into();
    group["apps"] = apps.iter().map(|app| json!({"name": app[0], "appId": app[1], "target": app[2], "executable": app[3], "program": app[4]})).collect();
    all.insert(id.clone(), group);
    write(path, all).then_some(id)
}

// Folder shortcuts are independent of a workspace's window layout.
// Never replace a group, a malformed file or an existing folder's entries.
fn add_shortcuts(path: &Path, id: &str, apps: &[App], lang: i32) -> Option<String> {
    let mut all: Map<String, Value> = match std::fs::read(path) {
        Ok(bytes) => serde_json::from_slice(&bytes).ok()?,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => Map::new(),
        _ => return None,
    };
    let key = if id.is_empty() {
        let key = (1..).map(|n: u32| format!("folder-{n}")).find(|k| !all.contains_key(k))?;
        let word = say(lang, ["앱 폴더", "App folder", "アプリフォルダー", "应用文件夹"]);
        let name = (1..).map(|n: u32| format!("{word} {n}")).find(|s| !all.values().any(|v| v["name"] == s.as_str()))?;
        all.insert(key.clone(), json!({"name":name, "apps":[], "windows":[]}));
        key
    } else {
        if !id.starts_with("folder-") {
            return None;
        }
        id.to_owned()
    };
    let folder = all.get_mut(&key)?;
    // Validate both sides of a drop before writing the folder once.
    if apps.is_empty() || apps.len() > MOST_APPS || (!id.is_empty() && apps.len() > 1) {
        return None;
    }
    for app in apps {
        let same = |a: &App| {
            if !app[1].is_empty() && !a[1].is_empty() {
                return a[1].eq_ignore_ascii_case(&app[1]);
            }
            let target = |a: &App| if a[2].is_empty() { 3 } else { 2 };
            a[target(a)].eq_ignore_ascii_case(&app[target(app)])
        };
        if apps_of(folder).iter().any(same) {
            return None;
        }
        let list = folder.get_mut("apps")?.as_array_mut()?;
        if list.len() >= MOST_APPS {
            return None;
        }
        list.push(json!({"name":app[0],"appId":app[1],"target":app[2],"executable":app[3],"program":app[4]}));
    }
    write(path, all).then_some(key)
}

/// # Safety
/// All three strings are valid UTF-16 buffers of the supplied lengths.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_add_app(path: *const u16, path_len: usize, id: *const u16, id_len: usize, row: *const u16, row_len: usize, lang: i32) -> OtbText {
    let text = string(row, row_len);
    let apps = apps_from(&text);
    if text.split('\0').count() != apps.len() || text.split('\0').any(|row| row.matches(FIELD).count() != 4) {
        return OtbText::EMPTY;
    }
    add_shortcuts(Path::new(&string(path, path_len)), &string(id, id_len), &apps, lang).unwrap_or_default().into()
}

/// A window that moved itself after it was put (many do once they have started) is put once more.
struct Put {
    window: HWND,
    place: usize,
    again: bool,
}

fn strayed(window: HWND, place: &Place) -> bool {
    let mut now = RECT::default();
    unsafe {
        match place.state {
            1 => !IsZoomed(window).as_bool(),
            2 => !IsIconic(window).as_bool(),
            _ => GetWindowRect(window, &mut now).is_ok() && [now.left, now.top, now.right, now.bottom] != place.rect,
        }
    }
}

static TURN: AtomicU32 = AtomicU32::new(0);

/// Windows go to their places as they appear. Another group that is opened takes over.
fn arrange(kept: Vec<Place>, all_open: bool) {
    let mine = TURN.fetch_add(1, Ordering::AcqRel) + 1;
    let until = std::time::Instant::now() + if all_open { LOOK * 3 } else { WAIT };
    let mut done: Vec<Put> = Vec::new();
    while std::time::Instant::now() < until && TURN.load(Ordering::Acquire) == mine {
        for one in done.iter_mut().filter(|one| one.again) {
            one.again = false;
            if unsafe { IsWindow(Some(one.window)) }.as_bool() && strayed(one.window, &kept[one.place]) {
                put(one.window, &kept[one.place]);
            }
        }
        let free: Vec<usize> = (0..kept.len()).filter(|k| !done.iter().any(|one| one.place == *k)).collect();
        if free.is_empty() && done.iter().all(|one| !one.again) {
            return;
        }
        let open: Vec<_> = open_windows().into_iter().filter(|open| !done.iter().any(|one| one.window == open.handle)).collect();
        let waiting: Vec<Place> = free.iter().map(|k| kept[*k].clone()).collect();
        let now: Vec<Place> = open.iter().map(|open| open.place.clone()).collect();
        // The lowest first, so that the one on top ends there.
        for (k, o) in matched(&waiting, &now).into_iter().rev() {
            put(open[o].handle, &waiting[k]);
            done.push(Put { window: open[o].handle, place: free[k], again: true });
        }
        std::thread::sleep(LOOK);
    }
}

/// Keeps `apps` and where their windows are now, as group `id` (empty: a new one). Its id; empty when it was not written.
///
/// # Safety
/// The texts hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_group_save(path: *const u16, path_len: usize, id: *const u16, id_len: usize, apps: *const u16, apps_len: usize, lang: i32) -> OtbText {
    let apps = apps_from(&String::from_utf16_lossy(slice(apps, apps_len)));
    if apps.is_empty() {
        return OtbText::EMPTY;
    }
    let places: Vec<Place> = open_windows().into_iter().map(|open| open.place).collect();
    save(Path::new(&string(path, path_len)), &string(id, id_len), apps, &places, lang).unwrap_or_default().into()
}

/// Its name and its apps, each ended by a zero; empty when there is no such group.
///
/// # Safety
/// As above.
#[no_mangle]
pub unsafe extern "C" fn otb_group_read(path: *const u16, path_len: usize, id: *const u16, id_len: usize) -> OtbText {
    match load(Path::new(&string(path, path_len))).get(&string(id, id_len)) {
        Some(group) => format!("{}\0{}", group["name"].as_str().unwrap_or_default(), told(&apps_of(group))).into(),
        None => OtbText::EMPTY,
    }
}

/// `what` 0 gives it the name `text`; 1 takes out the app at `index` (the last one with its group); 2 forgets it.
///
/// # Safety
/// As above.
#[no_mangle]
pub unsafe extern "C" fn otb_group_change(path: *const u16, path_len: usize, id: *const u16, id_len: usize, what: i32, index: usize, text: *const u16, text_len: usize) -> bool {
    let (path, id, text) = (string(path, path_len), string(id, id_len), string(text, text_len));
    change(Path::new(&path), &id, what, index, text.trim())
}

fn change(path: &Path, id: &str, what: i32, index: usize, text: &str) -> bool {
    let mut all = load(path);
    let Some(group) = all.get_mut(id) else { return false };
    match what {
        0 if text.is_empty() => return false,
        0 => group["name"] = text.into(),
        1 => {
            let Some(apps) = group["apps"].as_array_mut().filter(|apps| index < apps.len()) else { return false };
            let gone = apps.remove(index);
            let left = !apps.is_empty();
            if let Some(windows) = group["windows"].as_array_mut() {
                windows.retain(|window| window["program"] != gone["program"]);
            }
            if !left {
                all.remove(id);
            }
        }
        _ => {
            all.remove(id);
        }
    }
    write(path, all)
}

/// Puts the group's windows in place as they appear, and tells which of its apps have to be started for that (as
/// `otb_group_read` does, without the name).
///
/// # Safety
/// As above.
#[no_mangle]
pub unsafe extern "C" fn otb_group_open(path: *const u16, path_len: usize, id: *const u16, id_len: usize) -> OtbText {
    let all = load(Path::new(&string(path, path_len)));
    let Some(group) = all.get(&string(id, id_len)) else { return OtbText::EMPTY };
    let open: Vec<Place> = open_windows().into_iter().map(|open| open.place).collect();
    let (start, kept) = (missing(&apps_of(group), &open), from_json(group));
    let all_open = start.is_empty();
    if !kept.is_empty() {
        aside("app group", move || arrange(kept, all_open));
    }
    told(&start).into()
}

/// The file name of the program a window belongs to, in small letters.
///
/// # Safety
/// `window` is a window.
#[no_mangle]
pub unsafe extern "C" fn otb_window_program(window: HWND) -> OtbText {
    program_of(window).unwrap_or_default().into()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn row(name: &str, program: &str) -> String {
        [name, "", &format!("C:\\{program}"), "", program].join("\u{1f}") + "\0"
    }

    fn places(programs: &[&str]) -> Vec<Place> {
        let rows: Vec<Value> = programs.iter().map(|p| json!({"program": p, "class": "W", "title": "t", "state": 0, "rect": [0, 0, 10, 10]})).collect();
        from_json(&json!({"windows": rows}))
    }

    #[test]
    fn kept_named_and_changed() {
        let path = std::env::temp_dir().join(format!("otb-groups-{}.json", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let apps = apps_from(&(row("메모", "a.exe") + &row("메모", "a.exe") + &row("그림", "b.exe") + "nothing\0"));
        assert_eq!(apps.len(), 2);
        let id = save(&path, "", apps.clone(), &places(&["a.exe", "a.exe", "c.exe"]), 0).unwrap();
        let second = save(&path, "", apps.clone(), &[], 0).unwrap();
        assert_ne!(id, second);
        let all = load(&path);
        assert_eq!((all[&id]["name"].as_str(), all[&second]["name"].as_str()), (Some("앱 묶음 1"), Some("앱 묶음 2")));
        assert_eq!(from_json(&all[&id]).len(), 2);
        assert_eq!(apps_of(&all[&id]), apps);
        assert!(change(&path, &id, 0, 0, "업무") && !change(&path, &id, 0, 0, "") && !change(&path, "none", 2, 0, ""));
        // Kept anew it has its name still.
        assert_eq!(save(&path, &id, apps, &places(&["b.exe"]), 0).unwrap(), id);
        assert_eq!(load(&path)[&id]["name"], "업무");
        assert!(change(&path, &id, 1, 1, "") && from_json(&load(&path)[&id]).is_empty() && !change(&path, &id, 1, 5, ""));
        assert!(change(&path, &id, 1, 0, "") && !load(&path).contains_key(&id));
        let _ = std::fs::remove_file(&path);
    }

    #[test]
    fn independent_folders_keep_names_and_order() {
        let path = std::env::temp_dir().join(format!("otb-app-folders-{}.json", std::process::id()));
        let _ = std::fs::remove_file(&path);
        let app = |name: &str| apps_from(&row(name, name)).pop().unwrap();
        let add_shortcut = |p: &Path, id: &str, a: App, lang| add_shortcuts(p, id, &[a], lang);
        assert!(add_shortcuts(&path, "", &[app("a.exe"), app("A.exe")], 0).is_none());
        assert!(!path.exists());
        let id = add_shortcut(&path, "", app("a.exe"), 0).unwrap();
        assert!(change(&path, &id, 0, 0, "공부"));
        assert!(add_shortcut(&path, &id, app("A.exe"), 0).is_none());
        assert!(add_shortcut(&path, &id, app("b.exe"), 0).is_some());
        assert!(add_shortcut(&path, "g1", app("c.exe"), 0).is_none());
        let all = load(&path);
        assert_eq!(all[&id]["name"], "공부");
        assert_eq!(apps_of(&all[&id]), [app("a.exe"), app("b.exe")]);
        assert!(change(&path, &id, 1, 0, ""));
        assert_eq!(apps_of(&load(&path)[&id]), [app("b.exe")]);
        assert!(change(&path, &id, 1, 0, ""));
        assert!(load(&path).is_empty());
        let pair = add_shortcuts(&path, "", &[app("a.exe"), app("b.exe")], 0).unwrap();
        for i in 2..MOST_APPS {
            assert!(add_shortcut(&path, &pair, app(&format!("{i}.exe")), 0).is_some());
        }
        assert!(add_shortcut(&path, &pair, app("extra.exe"), 0).is_none());
        assert_eq!(apps_of(&load(&path)[&pair]).len(), MOST_APPS);
        std::fs::write(&path, b"invalid").unwrap();
        assert!(add_shortcut(&path, "", app("a.exe"), 0).is_none());
        assert_eq!(std::fs::read(&path).unwrap(), b"invalid");
        let _ = std::fs::remove_file(&path);
    }

    #[test]
    fn only_what_is_not_open_starts() {
        let apps = apps_from(&(row("메모", "a.exe") + &row("그림", "b.exe")));
        let start = missing(&apps, &places(&["b.exe", "c.exe"]));
        assert_eq!(start.len(), 1);
        assert_eq!(apps_from(&told(&start)), start);
        assert_eq!(missing(&apps, &[]).len(), 2);
    }
}
