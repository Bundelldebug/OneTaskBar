//! Files and folders: where they are, how large they are, and what this PC does at once for the search.

use crate::dates::{written, Day};
use crate::ffi::{filled, list, say, slice, string, terminated, wide, OtbText};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;
use windows::core::{w, PCWSTR, PWSTR};
use windows::Win32::Foundation::{FILETIME, LPARAM, SYSTEMTIME, WPARAM};
use windows::Win32::Storage::FileSystem::{FileTimeToLocalFileTime, GetFileAttributesExW, GetFileExInfoStandard, FILE_ATTRIBUTE_DIRECTORY, WIN32_FILE_ATTRIBUTE_DATA};
use windows::Win32::System::Com::{
    CoAllowSetForegroundWindow, CoCreateInstance, CoInitializeEx, CoTaskMemFree, CoUninitialize, CLSCTX_LOCAL_SERVER, COINIT_APARTMENTTHREADED, COINIT_DISABLE_OLE1DDE,
};
use windows::Win32::System::Power::SetSuspendState;
use windows::Win32::System::Shutdown::LockWorkStation;
use windows::Win32::System::Time::FileTimeToSystemTime;
use windows::Win32::UI::Shell::Common::ITEMIDLIST;
use windows::Win32::UI::Shell::{
    ApplicationActivationManager, IApplicationActivationManager, IShellItemArray, ILCreateFromPathW, ILFree, SHCreateShellItemArrayFromIDLists, SHEmptyRecycleBinW,
    SHOpenFolderAndSelectItems, SHParseDisplayName, ShellExecuteW, StrFormatByteSizeW,
};
use windows::Win32::UI::WindowsAndMessaging::{GetShellWindow, SendMessageTimeoutW, SC_MONITORPOWER, SMTO_ABORTIFHUNG, SW_SHOWNORMAL, WM_SYSCOMMAND};

/// COM on this thread for as long as it is kept.
pub struct Apartment(bool);

impl Apartment {
    pub fn enter() -> Apartment {
        Apartment(unsafe { CoInitializeEx(None, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) }.is_ok())
    }
}

impl Drop for Apartment {
    fn drop(&mut self) {
        if self.0 {
            unsafe { CoUninitialize() };
        }
    }
}

/// A piece of work nobody waits for, on a thread of its own.
pub fn aside(name: &str, work: impl FnOnce() + Send + 'static) -> bool {
    std::thread::Builder::new().name(name.into()).spawn(work).is_ok()
}

/// `work` when no other is going under `going`, waiting a while for one that is ending. True when it was done.
pub fn alone(going: &AtomicBool, work: impl FnOnce()) -> bool {
    for _ in 0..50 {
        if !going.swap(true, Ordering::AcqRel) {
            work();
            going.store(false, Ordering::Release);
            return true;
        }
        std::thread::sleep(Duration::from_millis(10));
    }
    false
}

/// Opens a file, a page or a program; `with` are its arguments.
pub fn open(file: &[u16], with: Option<&[u16]>, folder: Option<&[u16]>) -> bool {
    let (file, with, folder) = (terminated(file), with.map(terminated), folder.map(terminated));
    let pointer = |text: &Option<Vec<u16>>| text.as_ref().filter(|t| t.len() > 1).map_or(PCWSTR::null(), |t| PCWSTR(t.as_ptr()));
    unsafe { ShellExecuteW(None, w!("open"), PCWSTR(file.as_ptr()), pointer(&with), pointer(&folder), SW_SHOWNORMAL) }.0 as isize > 32
}

/// The folder of a file, with the file selected. On a worker: a network folder can take its time.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_show_in_folder(path: *const u16, len: usize) {
    let path = terminated(slice(path, len));
    aside("show in folder", move || {
        let _com = Apartment::enter();
        let place = ILCreateFromPathW(PCWSTR(path.as_ptr()));
        if !place.is_null() {
            let _ = SHOpenFolderAndSelectItems(place, None, 0);
            ILFree(Some(place));
        }
    });
}

/// "a" "b": as many as a command line holds.
pub fn arguments(paths: &[Vec<u16>]) -> Vec<u16> {
    const QUOTE: u16 = b'"' as u16;
    const SLASH: u16 = b'\\' as u16;
    let mut line = Vec::new();
    for path in paths {
        if line.len() + path.len() > 30_000 {
            break;
        }
        if !line.is_empty() {
            line.push(b' '.into());
        }
        line.push(QUOTE);
        line.extend(path);
        // "C:\" would escape its own closing quote.
        if path.last() == Some(&SLASH) {
            line.push(SLASH);
        }
        line.push(QUOTE);
    }
    line
}

fn open_packaged(app: &[u16], paths: &[Vec<u16>]) -> windows::core::Result<()> {
    unsafe {
        let mut items: Vec<*mut ITEMIDLIST> = Vec::new();
        for path in paths {
            let mut item = core::ptr::null_mut();
            if SHParseDisplayName(PCWSTR(terminated(path).as_ptr()), None, &mut item, 0, None).is_ok() && !item.is_null() {
                items.push(item);
            }
        }
        let known: Vec<*const ITEMIDLIST> = items.iter().map(|item| *item as *const _).collect();
        let opened = (|| {
            let array: IShellItemArray = SHCreateShellItemArrayFromIDLists(&known)?;
            let manager: IApplicationActivationManager = CoCreateInstance(&ApplicationActivationManager, None, CLSCTX_LOCAL_SERVER)?;
            let _ = CoAllowSetForegroundWindow(&manager, None);
            manager.ActivateForFile(PCWSTR(terminated(app).as_ptr()), &array, w!("open")).map(|_| ())
        })();
        for item in items {
            CoTaskMemFree(Some(item as *const _));
        }
        opened
    }
}

/// Opens files with an app, as a drop on its taskbar button: a packaged app through Windows, another by its `program`.
/// Called on a worker with COM set up.
///
/// # Safety
/// The pointers hold as many units as said; `paths` are ended by a zero each.
#[no_mangle]
pub unsafe extern "C" fn otb_open_files(app: *const u16, app_len: usize, program: *const u16, program_len: usize, paths: *const u16, paths_len: usize) -> bool {
    let (app, program, paths) = (slice(app, app_len), slice(program, program_len), list(paths, paths_len));
    if paths.is_empty() {
        return false;
    }
    (app.contains(&(b'!'.into())) && open_packaged(app, &paths).is_ok()) || (!program.is_empty() && open(program, Some(&arguments(&paths)), None))
}

// ---- facts ----

/// `known` is 0 when the file was not read: it is gone, or on the network, where asking can take long.
#[repr(C)]
#[derive(Default)]
pub struct OtbFileFacts {
    pub known: i32,
    pub folder: i32,
    pub year: i32,
    pub month: i32,
    pub day: i32,
    pub bytes: u64,
}

fn facts(path: &[u16]) -> Option<OtbFileFacts> {
    let mut data = WIN32_FILE_ATTRIBUTE_DATA::default();
    let (mut local, mut time) = (FILETIME::default(), SYSTEMTIME::default());
    unsafe {
        GetFileAttributesExW(PCWSTR(terminated(path).as_ptr()), GetFileExInfoStandard, &mut data as *mut _ as *mut _).ok()?;
        FileTimeToLocalFileTime(&data.ftLastWriteTime, &mut local).ok()?;
        FileTimeToSystemTime(&local, &mut time).ok()?;
    }
    Some(OtbFileFacts {
        known: 1,
        folder: (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY.0 != 0).into(),
        year: time.wYear.into(),
        month: time.wMonth.into(),
        day: time.wDay.into(),
        bytes: u64::from(data.nFileSizeHigh) << 32 | u64::from(data.nFileSizeLow),
    })
}

fn size_words(bytes: u64) -> String {
    let mut out = [0u16; 40];
    let made: PWSTR = unsafe { StrFormatByteSizeW(bytes.min(i64::MAX as u64) as i64, &mut out) };
    if made.is_null() { String::new() } else { filled(&out) }
}

/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_file_facts(path: *const u16, len: usize) -> OtbFileFacts {
    let path = slice(path, len);
    let network = path.starts_with(&[b'\\'.into(), b'\\'.into()]);
    if network { OtbFileFacts::default() } else { facts(path).unwrap_or_default() }
}

/// "1.2MB · 12월 21일 · C:\Users\...", the year only when it is not this one.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_file_words(facts: OtbFileFacts, path: *const u16, len: usize, lang: i32) -> OtbText {
    let path = string(path, len);
    let mut parts = Vec::new();
    if facts.known != 0 {
        if facts.folder == 0 {
            parts.push(size_words(facts.bytes));
        }
        let day = Day { year: facts.year, month: facts.month as u32, day: facts.day as u32 };
        let picture = if day.year == Day::today().year {
            ["M월 d일", "MMM d", "M月d日", "M月d日"]
        } else {
            ["yyyy년 M월 d일", "MMM d, yyyy", "yyyy年M月d日", "yyyy年M月d日"]
        };
        parts.push(written(&day.system(), lang, say(lang, picture)));
    }
    parts.push(path.rfind('\\').map_or(path.as_str(), |at| &path[..at]).to_string());
    parts.retain(|part| !part.is_empty());
    parts.join(" · ").into()
}

/// A kept file's size, or "folder", or that it is gone (`missing` is then set).
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_stash_words(path: *const u16, len: usize, lang: i32, missing: *mut bool) -> OtbText {
    let found = facts(slice(path, len));
    if let Some(missing) = missing.as_mut() {
        *missing = found.is_none();
    }
    match found {
        None => say(lang, ["파일을 찾을 수 없음", "File not found", "ファイルが見つかりません", "找不到文件"]).into(),
        Some(facts) if facts.folder != 0 => say(lang, ["폴더", "Folder", "フォルダー", "文件夹"]).into(),
        Some(facts) => size_words(facts.bytes).into(),
    }
}

// ---- this PC ----

/// The search's tasks, in the order `answers::pc_task` numbers them. On a thread of its own: sleeping returns only when
/// the PC wakes. The key that chose it is let go first, or it would wake the PC or the screen again.
#[no_mangle]
pub extern "C" fn otb_pc_task(task: i32) {
    aside("PC task", move || unsafe {
        match task {
            3 => {
                open(&wide("explorer.exe"), Some(&wide("shell:RecycleBinFolder")), None);
            }
            4 => {
                // Windows asks first, and shows its own progress.
                let _com = Apartment::enter();
                let _ = SHEmptyRecycleBinW(None, PCWSTR::null(), 0);
            }
            0..=2 => {
                std::thread::sleep(Duration::from_millis(600));
                match task {
                    0 => drop(LockWorkStation()),
                    1 => drop(SetSuspendState(false, false, false)),
                    _ => {
                        SendMessageTimeoutW(GetShellWindow(), WM_SYSCOMMAND, WPARAM(SC_MONITORPOWER as usize), LPARAM(2), SMTO_ABORTIFHUNG, 1000, None);
                    }
                }
            }
            _ => {}
        }
    });
}

/// The Windows settings page a quick settings toggle belongs to; empty without one.
///
/// # Safety
/// `key` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_toggle_page(key: *const u16, len: usize) -> OtbText {
    let page = match string(key, len).as_str() {
        "mute" => "sound",
        "theme" => "colors",
        "dnd" => "notifications",
        "efficiency" => "batterysaver",
        "awake" => "powersleep",
        "wifi" => "network-wifi",
        "bluetooth" | "buds" => "bluetooth",
        "startup" => "startupapps",
        "devices" => "connecteddevices",
        "night-light" => "nightlight",
        "second-screen" => "display",
        _ => return OtbText::EMPTY,
    };
    format!("ms-settings:{page}").into()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dropped_files_are_quoted() {
        let paths: Vec<Vec<u16>> = ["C:\\a b.txt", "D:\\"].iter().map(|p| p.encode_utf16().collect()).collect();
        assert_eq!(String::from_utf16_lossy(&arguments(&paths)), "\"C:\\a b.txt\" \"D:\\\\\"");
        let many = vec![vec![b'x' as u16; 1000]; 100];
        assert!(arguments(&many).len() < 32_000);
    }

    #[test]
    fn facts_of_files() {
        let windows: Vec<u16> = "C:\\Windows".encode_utf16().collect();
        assert!(facts(&windows).is_some_and(|f| f.folder == 1 && f.year > 2000));
        assert!(facts(&"C:\\no such file".encode_utf16().collect::<Vec<_>>()).is_none());
        assert!(size_words(1_289_748).contains("1.2"));
    }
}
