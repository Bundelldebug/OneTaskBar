//! A folder kept on the dock: what is in it, in which order, and files put into it.

use crate::ffi::{slice, string, terminated, wide, OtbText};
use crate::files::{aside, Apartment};
use std::cmp::Ordering;
use std::os::windows::fs::MetadataExt;
use std::path::Path;
use windows::core::PCWSTR;
use windows::Win32::Foundation::HWND;
use windows::Win32::System::Com::{CoCreateInstance, CLSCTX_ALL, CLSCTX_INPROC_SERVER};
use windows::Win32::UI::Shell::{
    FileOpenDialog, FileOperation, IFileOpenDialog, IFileOperation, IShellItem, SHCreateItemFromParsingName, StrCmpLogicalW, FOFX_ADDUNDORECORD, FOF_ALLOWUNDO, FOS_FORCEFILESYSTEM,
    FOS_PICKFOLDERS, SIGDN_FILESYSPATH,
};

/// More than anybody looks through in a small panel; Explorer shows the rest.
const MOST: usize = 600;
const UNSEEN: u32 = 0x2 | 0x4; // hidden, system

struct Entry {
    name: String,
    folder: bool,
    changed: u64,
}

/// As Explorer sorts names: "2" before "10".
fn by_name(a: &str, b: &str) -> Ordering {
    let (a, b) = (wide(a), wide(b));
    unsafe { StrCmpLogicalW(PCWSTR(a.as_ptr()), PCWSTR(b.as_ptr())) }.cmp(&0)
}

fn arranged(mut found: Vec<Entry>, newest: bool) -> Vec<Entry> {
    if newest {
        found.sort_by(|a, b| b.changed.cmp(&a.changed).then_with(|| by_name(&a.name, &b.name)));
    } else {
        found.sort_by(|a, b| b.folder.cmp(&a.folder).then_with(|| by_name(&a.name, &b.name)));
    }
    found
}

fn read(folder: &Path, newest: bool) -> Option<Vec<Entry>> {
    let mut found = Vec::new();
    for entry in std::fs::read_dir(folder).ok()?.flatten() {
        let Ok(facts) = entry.metadata() else { continue };
        if facts.file_attributes() & UNSEEN != 0 {
            continue;
        }
        found.push(Entry { name: entry.file_name().to_string_lossy().into_owned(), folder: facts.is_dir(), changed: facts.last_write_time().max(facts.creation_time()) });
    }
    Some(arranged(found, newest))
}

/// 1 a folder, 2 a file that is not a program or a shortcut to one, 0 anything else. Asks the disk.
fn kind(path: &Path) -> i32 {
    let program = path.extension().is_some_and(|end| ["exe", "lnk", "url", "appref-ms", "msc"].iter().any(|own| end.eq_ignore_ascii_case(own)));
    match std::fs::metadata(path) {
        Ok(facts) if facts.is_dir() => 1,
        Ok(_) if !program => 2,
        _ => 0,
    }
}

/// The entries, each "d" or "f" and its name. The first text is "ok", or "gone" for a folder that cannot be read.
///
/// # Safety
/// `path` holds `len` items.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_list(path: *const u16, len: usize, newest: bool) -> OtbText {
    let Some(found) = read(Path::new(&string(path, len)), newest) else { return "gone\0".into() };
    let mut texts = String::from("ok\0");
    for entry in found.iter().take(MOST) {
        texts.push(if entry.folder { 'd' } else { 'f' });
        texts.push_str(&entry.name);
        texts.push('\0');
    }
    texts.into()
}

/// # Safety
/// `path` holds `len` items.
#[no_mangle]
pub unsafe extern "C" fn otb_place_kind(path: *const u16, len: usize) -> i32 {
    kind(Path::new(&string(path, len)))
}

unsafe fn item(path: &[u16]) -> windows::core::Result<IShellItem> {
    let path = terminated(path);
    SHCreateItemFromParsingName(PCWSTR(path.as_ptr()), None)
}

fn drive(path: &[u16]) -> Vec<u16> {
    // "C:" or "\\server\share".
    let text = String::from_utf16_lossy(path).to_lowercase();
    let end = if text.starts_with(r"\\") { text.match_indices('\\').nth(3).map_or(text.len(), |(at, _)| at) } else { text.len().min(2) };
    text[..text.char_indices().map(|(at, _)| at).chain([text.len()]).take_while(|at| *at <= end).last().unwrap_or(0)].encode_utf16().collect()
}

/// Files dropped on the folder go into it as Explorer does it: moved on the same drive, else copied; `copy` always copies.
/// Windows shows its progress, asks about names that are taken, and Explorer's undo takes it back.
///
/// # Safety
/// `folder` holds `len` items, `files` as many as its length, each path ended by a zero.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_take(folder: *const u16, len: usize, files: *const u16, count: usize, copy: bool) -> bool {
    let folder = slice(folder, len).to_vec();
    let files: Vec<Vec<u16>> = slice(files, count).split(|c| *c == 0).filter(|path| !path.is_empty()).map(<[u16]>::to_vec).collect();
    if folder.is_empty() || files.is_empty() {
        return false;
    }
    aside("folder-take", move || {
        let _com = Apartment::enter();
        let _ = put(&folder, &files, copy, None);
    })
}

unsafe fn put(folder: &[u16], files: &[Vec<u16>], copy: bool, quiet: Option<u32>) -> windows::core::Result<()> {
    let work: IFileOperation = CoCreateInstance(&FileOperation, None, CLSCTX_ALL)?;
    let flags = FOF_ALLOWUNDO.0 | FOFX_ADDUNDORECORD.0 | quiet.unwrap_or(0);
    work.SetOperationFlags(windows::Win32::UI::Shell::FILEOPERATION_FLAGS(flags))?;
    let into = item(folder)?;
    for path in files {
        let from = item(path)?;
        if copy || drive(path) != drive(folder) {
            work.CopyItem(&from, &into, PCWSTR::null(), None)?;
        } else {
            work.MoveItem(&from, &into, PCWSTR::null(), None)?;
        }
    }
    work.PerformOperations()
}

/// Windows' own window for choosing a folder; empty when it was closed without one.
///
/// # Safety
/// `owner` is a window of this thread or null.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_pick(owner: HWND) -> OtbText {
    let picked = || -> windows::core::Result<String> {
        let dialog: IFileOpenDialog = CoCreateInstance(&FileOpenDialog, None, CLSCTX_INPROC_SERVER)?;
        dialog.SetOptions(dialog.GetOptions()? | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM)?;
        dialog.Show(Some(owner))?;
        let name = dialog.GetResult()?.GetDisplayName(SIGDN_FILESYSPATH)?;
        let path = name.to_string().unwrap_or_default();
        windows::Win32::System::Com::CoTaskMemFree(Some(name.0 as *const _));
        Ok(path)
    };
    picked().unwrap_or_default().into()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entry(name: &str, folder: bool, changed: u64) -> Entry {
        Entry { name: name.into(), folder, changed }
    }

    fn names(found: &[Entry]) -> Vec<&str> {
        found.iter().map(|one| one.name.as_str()).collect()
    }

    #[test]
    fn folders_first_then_as_explorer_counts() {
        let found = arranged(vec![entry("10.txt", false, 1), entry("2.txt", false, 9), entry("사진", true, 0)], false);
        assert_eq!(names(&found), ["사진", "2.txt", "10.txt"]);
    }

    #[test]
    fn newest_first_whatever_it_is() {
        let found = arranged(vec![entry("a", true, 1), entry("b", false, 9), entry("c", false, 5)], true);
        assert_eq!(names(&found), ["b", "c", "a"]);
    }

    #[test]
    fn drives_are_told_apart() {
        let of = |text: &str| drive(&text.encode_utf16().collect::<Vec<_>>());
        assert_eq!(of(r"C:\a\b"), of(r"c:\x"));
        assert_ne!(of(r"C:\a"), of(r"D:\a"));
        assert_eq!(of(r"\\nas\media\a"), of(r"\\NAS\media"));
        assert_ne!(of(r"\\nas\media\a"), of(r"\\nas\work\a"));
    }

    #[test]
    fn a_real_folder_is_read_and_takes_files() {
        let home = std::env::temp_dir().join(format!("otb-folder-{}", std::process::id()));
        let (from, into) = (home.join("from"), home.join("into"));
        std::fs::create_dir_all(&from).unwrap();
        std::fs::create_dir_all(into.join("sub")).unwrap();
        std::fs::write(from.join("하나.txt"), "1").unwrap();
        std::fs::write(from.join("둘.txt"), "2").unwrap();
        assert_eq!((kind(&into), kind(&from.join("둘.txt")), kind(&home.join("none"))), (1, 2, 0));
        let _com = Apartment::enter();
        let path = |path: &Path| path.to_string_lossy().encode_utf16().collect::<Vec<u16>>();
        // Silent, and without asking: nothing may come up during the tests.
        let quiet = Some(0x4 | 0x10 | 0x400);
        unsafe {
            put(&path(&into), &[path(&from.join("하나.txt"))], false, quiet).unwrap();
            put(&path(&into), &[path(&from.join("둘.txt"))], true, quiet).unwrap();
        }
        assert!(!from.join("하나.txt").exists() && from.join("둘.txt").exists());
        assert_eq!(names(&read(&into, false).unwrap()), ["sub", "둘.txt", "하나.txt"]);
        assert!(read(&home.join("none"), false).is_none());
        std::fs::remove_dir_all(&home).unwrap();
    }
}
