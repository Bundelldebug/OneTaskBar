//! The owner's own arrangement in one file: the settings, the dock's and Start's pins, the app folders, the widgets, the
//! kept texts and the kept places of windows.
//! Sign-ins and anything secret stay on this PC, and so do the history lists. The data files themselves are read and
//! written by the C++ side (shell/DataStore), which knows when they may be.

use crate::ffi::{slice, terminated, OtbText};
use core::ffi::c_void;
use serde_json::{json, Map, Value};
use std::io::Write;
use std::os::windows::ffi::OsStringExt;
use std::path::PathBuf;
use windows::core::PCWSTR;
use windows::Win32::Storage::FileSystem::{MoveFileExW, MOVEFILE_REPLACE_EXISTING, MOVEFILE_WRITE_THROUGH};

/// Its name in the backup, its data file and whether it is a list.
const PARTS: [(&str, &str, bool); 9] = [
    ("settings", "settings.json", false),
    ("dockPins", "dock-pins.json", true),
    ("layout", "layout.json", false),
    ("startPins", "start-pins.json", true),
    ("appFolders", "apps-layout.json", true),
    ("widgets", "desktop-widgets.json", true),
    ("snippets", "snippets.json", false),
    ("windowLayouts", "window-layouts.json", false),
    ("appGroups", "groups.json", false),
];
const APP: &str = "OneTaskBar";
const LARGEST: u64 = 32 * 1024 * 1024;

/// A sign-in or a key: encrypted for this Windows account, of no use elsewhere, and nobody else's business.
fn private(name: &str) -> bool {
    let name = name.to_ascii_lowercase();
    ["secret", "token", "password", "credential"].iter().any(|word| name.contains(word))
}

/// Without the private entries, however deep they are.
fn open_part(value: &Value) -> Value {
    match value {
        Value::Object(entries) => Value::Object(entries.iter().filter(|(name, _)| !private(name)).map(|(name, value)| (name.clone(), open_part(value))).collect()),
        Value::Array(items) => Value::Array(items.iter().map(open_part).collect()),
        other => other.clone(),
    }
}

fn fits(value: &Value, list: bool) -> bool {
    if list { value.is_array() } else { value.is_object() }
}

/// The parts that are there, in the order of PARTS.
type Files = [Option<Value>; PARTS.len()];

fn pack(files: &Files) -> String {
    let kept: Map<String, Value> =
        PARTS.iter().zip(files).filter_map(|((key, _, list), value)| value.as_ref().filter(|v| fits(v, *list)).map(|v| (key.to_string(), open_part(v)))).collect();
    json!({"app": APP, "kind": "backup", "version": 1, "files": kept}).to_string()
}

/// The whole file is checked before anything is written.
fn unpack(text: &str) -> Option<Files> {
    let mut all: Value = serde_json::from_str(text).ok()?;
    if all["app"] != APP || all["kind"] != "backup" || all["version"].as_f64() != Some(1.) || !all["files"]["settings"].is_object() {
        return None;
    }
    let mut files = Files::default();
    for (slot, (key, _, list)) in files.iter_mut().zip(PARTS) {
        if let Some(value) = all["files"].get_mut(key).map(Value::take) {
            *slot = Some(fits(&value, list).then_some(value)?);
        }
    }
    Some(files)
}

/// The settings to write: the backup's, with this PC's own sign-ins, none of which is taken from a file.
fn merged(from: &Value, here: Option<&Value>) -> Value {
    let mut made = open_part(from);
    if let (Value::Object(made), Some(Value::Object(here))) = (&mut made, here) {
        made.extend(here.iter().filter(|(name, _)| private(name)).map(|(name, value)| (name.clone(), value.clone())));
    }
    made
}

/// The C++ side's data store. `load` answers the file as UTF-8 through `otb_backup_give` (nothing for a missing file)
/// and false for a damaged one; `save` writes it as the app does.
#[repr(C)]
pub struct OtbStore {
    load: unsafe extern "C" fn(name: *const u8, name_len: usize, into: *mut c_void) -> bool,
    save: unsafe extern "C" fn(name: *const u8, name_len: usize, text: *const u8, len: usize) -> bool,
}

/// # Safety
/// `into` is what `load` was given; `text` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn otb_backup_give(into: *mut c_void, text: *const u8, len: usize) {
    if let Some(into) = (into as *mut Vec<u8>).as_mut() {
        *into = slice(text, len).to_vec();
    }
}

impl OtbStore {
    fn read(&self) -> Option<Files> {
        let mut files = Files::default();
        for (slot, (_, name, _)) in files.iter_mut().zip(PARTS) {
            let mut text: Vec<u8> = Vec::new();
            if !unsafe { (self.load)(name.as_ptr(), name.len(), &mut text as *mut _ as *mut c_void) } {
                return None;
            }
            if !text.is_empty() {
                *slot = Some(serde_json::from_slice(&text).ok()?).filter(|value: &Value| !value.is_null());
            }
        }
        Some(files)
    }

    fn write(&self, name: &str, value: &Value) -> bool {
        let text = value.to_string();
        unsafe { (self.save)(name.as_ptr(), name.len(), text.as_ptr(), text.len()) }
    }
}

/// Through a file beside it, so that a backup is whole or not there.
fn write_file(path: &[u16], text: &str) -> bool {
    let mut beside = path.to_vec();
    beside.extend(".part".encode_utf16());
    let part = PathBuf::from(std::ffi::OsString::from_wide(&beside));
    let written = std::fs::File::create(&part).and_then(|mut file| file.write_all(text.as_bytes()).and_then(|()| file.sync_all()));
    let (from, to) = (terminated(&beside), terminated(path));
    let done = written.is_ok() && unsafe { MoveFileExW(PCWSTR(from.as_ptr()), PCWSTR(to.as_ptr()), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) }.is_ok();
    if !done {
        let _ = std::fs::remove_file(&part);
    }
    done
}

/// # Safety
/// `path` holds `len` units and the store's functions stay valid.
#[no_mangle]
pub unsafe extern "C" fn otb_backup_save(path: *const u16, len: usize, store: OtbStore) -> bool {
    store.read().is_some_and(|files| write_file(slice(path, len), &pack(&files)))
}

/// 0 restored, 1 not a backup of this app, 2 failed with everything as it was. What was there is kept in the file `kept`.
/// The app has to start again to show it.
///
/// # Safety
/// The paths hold as many units as said and the store's functions stay valid.
#[no_mangle]
pub unsafe extern "C" fn otb_backup_restore(path: *const u16, len: usize, kept: *const u16, kept_len: usize, store: OtbStore) -> i32 {
    let path = PathBuf::from(std::ffi::OsString::from_wide(slice(path, len)));
    let small = std::fs::metadata(&path).is_ok_and(|data| data.len() <= LARGEST);
    let Some(files) = small.then(|| std::fs::read_to_string(&path).ok()).flatten().as_deref().and_then(unpack) else { return 1 };
    let Some(before) = store.read() else { return 2 };
    if !write_file(slice(kept, kept_len), &pack(&before)) {
        return 2;
    }
    for (i, (_, name, _)) in PARTS.iter().enumerate() {
        let Some(value) = &files[i] else { continue };
        let value = if i == 0 { merged(value, before[0].as_ref()) } else { value.clone() };
        if store.write(name, &value) {
            continue;
        }
        for back in 0..i {
            if let Some(value) = &before[back] {
                store.write(PARTS[back].1, value);
            } else if files[back].is_some() {
                // Best effort when a rollback restores a part that did not exist before.
                let empty = if PARTS[back].2 { json!([]) } else { Value::Null };
                store.write(PARTS[back].1, &empty);
            }
        }
        return 2;
    }
    0
}

/// The name a new backup is offered under.
#[no_mangle]
pub extern "C" fn otb_backup_name() -> OtbText {
    format!("OneTaskBar-{}.json", crate::dates::Day::today().iso()).into()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn files(settings: Value) -> Files {
        let mut files = Files::default();
        files[0] = Some(settings);
        files[1] = Some(json!([{"Key": "check.app"}]));
        files
    }

    #[test]
    fn nothing_secret_leaves_or_comes_in() {
        let text = pack(&files(json!({"DockEdge": 1, "GoogleTasksClientSecret": "kept", "Deep": {"refreshToken": "kept", "ok": true}})));
        assert!(!text.contains("kept"));
        let back = unpack(&text).unwrap();
        assert_eq!(back[0], Some(json!({"DockEdge": 1, "Deep": {"ok": true}})));
        assert_eq!(back[1], Some(json!([{"Key": "check.app"}])));
        let made = merged(&json!({"DockEdge": 1, "ApiToken": "foreign"}), Some(&json!({"DockEdge": 3, "ClientSecret": "own"})));
        assert_eq!(made, json!({"DockEdge": 1, "ClientSecret": "own"}));
    }

    #[test]
    fn other_files_are_refused() {
        for text in [
            "{\"DockEdge\":0}", "", "[]", "null",
            "{\"app\":\"VeloraBar\",\"kind\":\"backup\",\"version\":1,\"files\":{\"settings\":{}}}",
            "{\"app\":\"OneTaskBar\",\"kind\":\"backup\",\"version\":2,\"files\":{\"settings\":{}}}",
            "{\"app\":\"OneTaskBar\",\"kind\":\"backup\",\"version\":1,\"files\":{\"settings\":{},\"dockPins\":{}}}",
        ] {
            assert!(unpack(text).is_none(), "{text}");
        }
        assert!(unpack("{\"app\":\"OneTaskBar\",\"kind\":\"backup\",\"version\":1,\"files\":{\"settings\":{}}}").is_some());
    }
}
