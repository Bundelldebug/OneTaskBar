//! Being told by Windows instead of asking again and again.

use crate::ffi::{slice, terminated};
use std::io::Read;
use std::os::windows::ffi::OsStringExt;
use windows::core::{Owned, PCWSTR};
use windows::Win32::Foundation::{HANDLE, WAIT_OBJECT_0};
use windows::Win32::Storage::FileSystem::{FindCloseChangeNotification, FindFirstChangeNotificationW, FindNextChangeNotification, FILE_NOTIFY_CHANGE_FILE_NAME};
use windows::Win32::System::Registry::{RegNotifyChangeKeyValue, RegOpenKeyExW, HKEY, HKEY_CURRENT_USER, KEY_NOTIFY, REG_NOTIFY_CHANGE_LAST_SET, REG_NOTIFY_CHANGE_NAME};
use windows::Win32::System::SystemInformation::GetTickCount;
use windows::Win32::System::Threading::{CreateEventW, WaitForSingleObject};
use windows::Win32::UI::Input::KeyboardAndMouse::{GetLastInputInfo, LASTINPUTINFO};

/// A key of the user's registry and what is under it.
pub struct KeyWatch {
    path: Vec<u16>,
    event: Option<Owned<HANDLE>>,
    key: Option<Owned<HKEY>>, // open while Windows is watching it
}

impl KeyWatch {
    fn arm(&mut self) -> Option<()> {
        unsafe {
            if self.event.is_none() {
                self.event = Some(Owned::new(CreateEventW(None, false, false, None).ok()?));
            }
            if self.key.is_none() {
                let mut key = HKEY::default();
                RegOpenKeyExW(HKEY_CURRENT_USER, PCWSTR(self.path.as_ptr()), None, KEY_NOTIFY, &mut key).ok().ok()?;
                self.key = Some(Owned::new(key));
            }
            let (key, event) = (self.key.as_ref()?, self.event.as_ref()?);
            RegNotifyChangeKeyValue(**key, true, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, Some(**event), true).ok().ok()
        }
    }

    /// True when something was written since the last call, at the first one, and whenever Windows cannot tell.
    fn changed(&mut self) -> bool {
        if let (Some(event), Some(_)) = (&self.event, &self.key) {
            if unsafe { WaitForSingleObject(**event, 0) } != WAIT_OBJECT_0 {
                return false;
            }
        }
        if self.arm().is_none() {
            self.key = None;
        }
        true
    }
}

/// Used by one thread, which stays: Windows ends the watch with the thread that asked for it.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_key_watch_new(path: *const u16, len: usize) -> *mut KeyWatch {
    Box::into_raw(Box::new(KeyWatch { path: terminated(slice(path, len)), event: None, key: None }))
}

/// # Safety
/// `watch` comes from `otb_key_watch_new`.
#[no_mangle]
pub unsafe extern "C" fn otb_key_watch_changed(watch: *mut KeyWatch) -> bool {
    watch.as_mut().is_none_or(KeyWatch::changed)
}

/// # Safety
/// `watch` comes from `otb_key_watch_new` and is given back once.
#[no_mangle]
pub unsafe extern "C" fn otb_key_watch_free(watch: *mut KeyWatch) {
    if !watch.is_null() {
        drop(Box::from_raw(watch));
    }
}

/// The names in a folder.
pub struct FolderWatch {
    path: Vec<u16>,
    names: Option<HANDLE>, // while Windows is watching them
}

impl FolderWatch {
    /// True when a name was added, taken away or changed since the last call, at the first one, and whenever Windows
    /// cannot tell. Watching goes on before the caller reads, so nothing falls in between.
    fn changed(&mut self) -> bool {
        unsafe {
            match self.names {
                Some(names) if WaitForSingleObject(names, 0) != WAIT_OBJECT_0 => return false,
                Some(names) if FindNextChangeNotification(names).is_ok() => (),
                _ => {
                    self.let_go();
                    self.names = FindFirstChangeNotificationW(PCWSTR(self.path.as_ptr()), false, FILE_NOTIFY_CHANGE_FILE_NAME).ok();
                }
            }
        }
        true
    }

    fn let_go(&mut self) {
        if let Some(names) = self.names.take() {
            let _ = unsafe { FindCloseChangeNotification(names) };
        }
    }
}

impl Drop for FolderWatch {
    fn drop(&mut self) {
        self.let_go();
    }
}

/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_watch_new(path: *const u16, len: usize) -> *mut FolderWatch {
    Box::into_raw(Box::new(FolderWatch { path: terminated(slice(path, len)), names: None }))
}

/// # Safety
/// `watch` comes from `otb_folder_watch_new`.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_watch_changed(watch: *mut FolderWatch) -> bool {
    watch.as_mut().is_none_or(FolderWatch::changed)
}

/// # Safety
/// `watch` comes from `otb_folder_watch_new` and is given back once.
#[no_mangle]
pub unsafe extern "C" fn otb_folder_watch_free(watch: *mut FolderWatch) {
    if !watch.is_null() {
        drop(Box::from_raw(watch));
    }
}

/// SQLite counts every change of a database in its header (bytes 24 to 27), except in the write-ahead mode (bytes 18 and
/// 19 are then 2).
fn sqlite_version(head: &[u8; 28]) -> u64 {
    if !head.starts_with(b"SQLite format 3\0") || head[18..20] != [1, 1] {
        return 0;
    }
    1 << 32 | u64::from(u32::from_be_bytes([head[24], head[25], head[26], head[27]]))
}

/// The same number again: the rows are the same. 0 when the file cannot tell.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_sqlite_version(path: *const u16, len: usize) -> u64 {
    let path = std::path::PathBuf::from(std::ffi::OsString::from_wide(slice(path, len)));
    let mut head = [0; 28];
    // Shared with the browser, which keeps it open, for reading, writing and deleting (the default here).
    std::fs::File::open(path).and_then(|mut file| file.read_exact(&mut head)).map_or(0, |()| sqlite_version(&head))
}

/// How long to wait between two looks: twice the usual once nobody has touched the PC for more than a minute, five times
/// while no display is on.
fn unhurried(usual: u32, idle: u32, seen: bool) -> u32 {
    if !seen {
        usual.saturating_mul(5)
    } else if idle > 60_000 {
        usual.saturating_mul(2)
    } else {
        usual
    }
}

/// `usual` milliseconds between two looks at what only the eye follows, or twice that while nobody uses the PC.
#[no_mangle]
pub extern "C" fn otb_idle_pause(usual: u32) -> u32 {
    let mut last = LASTINPUTINFO { cbSize: size_of::<LASTINPUTINFO>() as u32, dwTime: 0 };
    if unsafe { GetLastInputInfo(&mut last) }.as_bool() {
        unhurried(usual, unsafe { GetTickCount() }.wrapping_sub(last.dwTime), crate::display::otb_display_on())
    } else {
        usual
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_quiet_key_is_read_once() {
        let mut watch = KeyWatch { path: "Control Panel\\International\0".encode_utf16().collect(), event: None, key: None };
        assert!(watch.changed());
        assert!(!watch.changed());
        let mut missing = KeyWatch { path: "Software\\No such key of ours\0".encode_utf16().collect(), event: None, key: None };
        assert!(missing.changed() && missing.changed());
    }

    #[test]
    fn a_quiet_folder_is_read_once() {
        let folder = std::env::temp_dir().join(format!("otb-folder-watch-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let mut watch = FolderWatch { path: folder.to_str().unwrap().encode_utf16().chain([0]).collect(), names: None };
        assert!(watch.changed());
        assert!(!watch.changed());
        let (part, whole) = (folder.join("a.crdownload"), folder.join("a.zip"));
        let steps: [&dyn Fn(); 3] = [&|| std::fs::write(&part, "a").unwrap(), &|| std::fs::rename(&part, &whole).unwrap(), &|| std::fs::remove_file(&whole).unwrap()];
        for step in steps {
            step();
            // One change can be told in two parts.
            assert!((0..100).any(|_| {
                std::thread::sleep(std::time::Duration::from_millis(5));
                watch.changed()
            }));
            std::thread::sleep(std::time::Duration::from_millis(50));
            while watch.changed() {}
            assert!(!watch.changed());
        }
        drop(watch);
        std::fs::remove_dir(&folder).unwrap();
        let mut missing = FolderWatch { path: folder.to_str().unwrap().encode_utf16().chain([0]).collect(), names: None };
        assert!(missing.changed() && missing.changed());
    }

    #[test]
    fn slower_only_when_nobody_is_there() {
        assert_eq!((unhurried(3000, 0, true), unhurried(3000, 60_000, true), unhurried(3000, 60_001, true)), (3000, 3000, 6000));
        assert_eq!(unhurried(3000, 60_001, false), 15000);
        assert!([3000, 6000].contains(&otb_idle_pause(3000)));
    }

    #[test]
    fn database_versions() {
        let mut head = [0; 28];
        assert_eq!(sqlite_version(&head), 0);
        head[..16].copy_from_slice(b"SQLite format 3\0");
        (head[18], head[19], head[27]) = (1, 1, 7);
        assert_eq!(sqlite_version(&head), 1 << 32 | 7);
        head[18] = 2;
        assert_eq!(sqlite_version(&head), 0);
    }
}
