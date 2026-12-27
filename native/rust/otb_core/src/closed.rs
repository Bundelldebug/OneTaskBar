//! The folders whose File Explorer windows were closed, so that they can be opened again. Kept in memory only.

use crate::ffi::OtbText;
use crate::files::{aside, Apartment};
use core::ffi::c_void;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;
use windows::core::{Interface, HSTRING, PWSTR};
use windows::Win32::Foundation::HWND;
use windows::Win32::System::Com::{CoCreateInstance, CLSCTX_ALL};
use windows::Win32::System::Variant::VARIANT;
use windows::Win32::UI::Shell::{IShellWindows, IWebBrowser2, PathCreateFromUrlW, ShellWindows};
use windows::Win32::UI::WindowsAndMessaging::IsWindow;

const MOST: usize = 10;

#[derive(Default)]
struct Folders {
    open: HashMap<isize, String>,
    /// The last one first.
    closed: Vec<String>,
}

impl Folders {
    /// What is open now; whatever was and is no longer has been closed.
    fn see(&mut self, now: HashMap<isize, String>, gone: impl Fn(isize) -> bool) {
        let mut left: Vec<(isize, String)> = self.open.drain().filter(|(window, _)| !now.contains_key(window)).collect();
        left.sort();
        self.open = now;
        for (window, path) in left {
            if gone(window) {
                self.closed.retain(|known| !known.eq_ignore_ascii_case(&path));
                self.closed.insert(0, path);
            } else {
                // Not told this time, but still there.
                self.open.insert(window, path);
            }
        }
        self.closed.truncate(MOST);
    }

    fn offered(&self) -> Vec<String> {
        self.closed.iter().filter(|path| !self.open.values().any(|open| open.eq_ignore_ascii_case(path))).cloned().collect()
    }
}

static FOLDERS: Mutex<Option<Folders>> = Mutex::new(None);
static GOING: AtomicBool = AtomicBool::new(false);
static AGAIN: AtomicBool = AtomicBool::new(false);

/// "file:///C:/a%20b" as a path; nothing for places that have none ("This PC").
fn path_of(url: &HSTRING) -> Option<String> {
    let mut buffer = [0u16; 1024];
    let mut length = buffer.len() as u32;
    unsafe { PathCreateFromUrlW(url, PWSTR(buffer.as_mut_ptr()), &mut length, 0) }.ok()?;
    let path = String::from_utf16_lossy(&buffer[..(length as usize).min(buffer.len())]);
    (path.len() > 2 && (path.as_bytes()[1] == b':' || path.starts_with("\\\\"))).then_some(path)
}

fn read() -> Option<HashMap<isize, String>> {
    unsafe {
        let windows: IShellWindows = CoCreateInstance(&ShellWindows, None, CLSCTX_ALL).ok()?;
        let mut open = HashMap::new();
        for at in 0..windows.Count().ok()? {
            let Ok(window) = windows.Item(&VARIANT::from(at)).and_then(|item| item.cast::<IWebBrowser2>()) else { continue };
            let (Ok(handle), Ok(url)) = (window.HWND(), window.LocationURL()) else { continue };
            if let Some(path) = path_of(&HSTRING::from_wide(&url)) {
                open.insert(handle.0 as isize, path);
            }
        }
        Some(open)
    }
}

/// File Explorer's windows changed: what they show is read aside.
#[no_mangle]
pub extern "C" fn otb_folders_changed() {
    AGAIN.store(true, Ordering::Release);
    if GOING.swap(true, Ordering::AcqRel) {
        return;
    }
    let started = aside("otb-folders", || {
        let _com = Apartment::enter();
        loop {
            while AGAIN.swap(false, Ordering::AcqRel) {
                // A window that has just come does not know its folder yet.
                std::thread::sleep(std::time::Duration::from_millis(400));
                if let Some(now) = read() {
                    let gone = |window: isize| !unsafe { IsWindow(Some(HWND(window as *mut c_void))) }.as_bool();
                    FOLDERS.lock().unwrap_or_else(|e| e.into_inner()).get_or_insert_default().see(now, gone);
                }
            }
            GOING.store(false, Ordering::Release);
            if !AGAIN.load(Ordering::Acquire) || GOING.swap(true, Ordering::AcqRel) {
                break;
            }
        }
    });
    if !started {
        GOING.store(false, Ordering::Release);
    }
}

/// The closed folders, the last one first; those open again are left out.
#[no_mangle]
pub extern "C" fn otb_folders_closed() -> OtbText {
    let paths = FOLDERS.lock().unwrap_or_else(|e| e.into_inner()).as_ref().map(Folders::offered).unwrap_or_default();
    OtbText::wide(paths.iter().flat_map(|path| path.encode_utf16().chain([0])).collect())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn open(some: &[(isize, &str)]) -> HashMap<isize, String> {
        some.iter().map(|(window, path)| (*window, path.to_string())).collect()
    }

    #[test]
    fn a_closed_folder_is_kept_once_and_first() {
        let mut folders = Folders::default();
        folders.see(open(&[(1, "C:\\a"), (2, "C:\\b")]), |_| true);
        assert!(folders.offered().is_empty());
        folders.see(open(&[(2, "C:\\b")]), |_| true);
        folders.see(open(&[]), |_| true);
        assert_eq!(folders.offered(), ["C:\\b", "C:\\a"]);
        folders.see(open(&[(3, "c:\\A")]), |_| true);
        assert_eq!(folders.offered(), ["C:\\b"]);
        folders.see(open(&[]), |_| true);
        assert_eq!(folders.offered(), ["c:\\A", "C:\\b"]);
    }

    #[test]
    fn going_elsewhere_or_silence_is_no_closing() {
        let mut folders = Folders::default();
        folders.see(open(&[(1, "C:\\a")]), |_| true);
        folders.see(open(&[(1, "C:\\b")]), |_| true);
        folders.see(open(&[]), |_| false);
        assert!(folders.offered().is_empty() && folders.open.len() == 1);
    }

    #[test]
    fn addresses_become_paths() {
        assert_eq!(path_of(&HSTRING::from("file:///C:/My%20Files")).as_deref(), Some("C:\\My Files"));
        assert_eq!(path_of(&HSTRING::from("")), None);
    }
}
