//! Windows go back to where they were when the same monitors are there again: for each set of monitors the places are
//! remembered, in memory only, and put back once a set that was seen before has come to rest.

use crate::files::aside;
use crate::layouts::{open_windows, program_of, put, Place};
use core::ffi::c_void;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::Mutex;
use std::time::Duration;
use windows::core::BOOL;
use windows::Win32::Foundation::{HWND, LPARAM, RECT};
use windows::Win32::Graphics::Gdi::{EnumDisplayMonitors, GetMonitorInfoW, HDC, HMONITOR, MONITORINFO, MONITORINFOEXW};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::UI::WindowsAndMessaging::IsWindow;

/// The monitors: which ones, where and how large. The same set gives the same words.
type Set = Vec<(String, [i32; 4])>;
type Places = Vec<(isize, Place)>;

#[derive(Default)]
struct Kept {
    now: Set,
    sets: HashMap<Set, Places>,
}

impl Kept {
    /// The places while `set` is there. Another set than the last one is on its way: Windows may have moved everything
    /// already, so nothing is written down until `arrived`.
    fn note(&mut self, set: &Set, places: impl FnOnce() -> Places) {
        if self.now.is_empty() {
            self.now = set.clone();
        }
        if self.now == *set {
            // More sets than anybody has are not kept.
            if self.sets.len() >= 8 && !self.sets.contains_key(set) {
                self.sets.clear();
            }
            self.sets.insert(set.clone(), places());
        }
    }

    /// `set` has come to rest: where everything was the last time.
    fn arrived(&mut self, set: Set) -> Places {
        if self.now == set {
            return Places::new();
        }
        self.now = set;
        self.sets.get(&self.now).cloned().unwrap_or_default()
    }
}

static KEPT: Mutex<Option<Kept>> = Mutex::new(None);
static ON: AtomicBool = AtomicBool::new(false);
static NOTING: AtomicBool = AtomicBool::new(false);
static WAITING: AtomicBool = AtomicBool::new(false);
static NOTED: AtomicU64 = AtomicU64::new(0);

unsafe extern "system" fn each(monitor: HMONITOR, _: HDC, _: *mut RECT, into: LPARAM) -> BOOL {
    let mut info = MONITORINFOEXW { monitorInfo: MONITORINFO { cbSize: size_of::<MONITORINFOEXW>() as u32, ..Default::default() }, ..Default::default() };
    if GetMonitorInfoW(monitor, &mut info as *mut _ as *mut MONITORINFO).as_bool() {
        let at = info.monitorInfo.rcMonitor;
        (*(into.0 as *mut Set)).push((crate::ffi::filled(&info.szDevice), [at.left, at.top, at.right, at.bottom]));
    }
    true.into()
}

fn monitors() -> Set {
    let mut set = Set::new();
    let _ = unsafe { EnumDisplayMonitors(None, None, Some(each), LPARAM(&mut set as *mut _ as isize)) };
    set.sort();
    set
}

fn places() -> Places {
    open_windows().into_iter().map(|open| (open.handle.0 as isize, open.place)).collect()
}

fn with<T>(work: impl FnOnce(&mut Kept) -> T) -> T {
    work(KEPT.lock().unwrap_or_else(|e| e.into_inner()).get_or_insert_default())
}

#[no_mangle]
pub extern "C" fn otb_screens_keep(on: bool) {
    if ON.swap(on, Ordering::AcqRel) && !on {
        *KEPT.lock().unwrap_or_else(|e| e.into_inner()) = None;
    }
}

/// Windows came, went or changed places: written down aside, every fifteen seconds at most.
#[no_mangle]
pub extern "C" fn otb_screens_note() {
    let now = unsafe { GetTickCount64() };
    if !ON.load(Ordering::Acquire) || WAITING.load(Ordering::Acquire) || now.saturating_sub(NOTED.load(Ordering::Acquire)) < 15_000 || NOTING.swap(true, Ordering::AcqRel) {
        return;
    }
    NOTED.store(now, Ordering::Release);
    if !aside("otb-screens", || {
        let set = monitors();
        with(|kept| kept.note(&set, places));
        NOTING.store(false, Ordering::Release);
    }) {
        NOTING.store(false, Ordering::Release);
    }
}

/// The monitors change. Told several times for one plug; what follows waits until they have been the same for a while.
#[no_mangle]
pub extern "C" fn otb_screens_changed() {
    if !ON.load(Ordering::Acquire) || WAITING.swap(true, Ordering::AcqRel) {
        return;
    }
    if !aside("otb-screens", || {
        let mut set = monitors();
        for _ in 0..20 {
            std::thread::sleep(Duration::from_millis(1200));
            let now = monitors();
            if !now.is_empty() && now == set {
                break;
            }
            set = now;
        }
        for (window, place) in with(|kept| kept.arrived(set)).into_iter().rev() {
            let window = HWND(window as *mut c_void);
            if unsafe { IsWindow(Some(window)) }.as_bool() && program_of(window).as_deref() == Some(place.program.as_str()) {
                put(window, &place);
            }
        }
        WAITING.store(false, Ordering::Release);
    }) {
        WAITING.store(false, Ordering::Release);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn set(names: &[&str]) -> Set {
        names.iter().map(|name| (name.to_string(), [0, 0, 1920, 1080])).collect()
    }

    #[test]
    fn each_set_has_its_own_places() {
        let place = |x: i32| crate::layouts::from_json(&serde_json::json!({"windows": [{"program": "a", "class": "b", "title": "c", "state": 0, "rect": [x, 0, x + 100, 100]}]})).remove(0);
        let mut kept = Kept::default();
        let (two, one) = (set(&["1", "2"]), set(&["1"]));
        kept.note(&two, || vec![(7, place(2000))]);
        // Unplugged: Windows has pushed the window over, which is not to be written down for the two.
        kept.note(&one, || vec![(7, place(5))]);
        assert!(kept.arrived(one.clone()).is_empty());
        kept.note(&one, || vec![(7, place(300))]);
        let back = kept.arrived(two.clone());
        assert_eq!((back.len(), back[0].1.rect[0]), (1, 2000));
        assert!(kept.arrived(two).is_empty());
        assert_eq!(kept.arrived(one)[0].1.rect[0], 300);
    }
}
