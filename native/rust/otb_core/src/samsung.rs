//! Samsung Settings' performance mode and battery protection. What is set is read from the registry its service writes.
//! The service takes changes only from Samsung's own programs, so a change is made where the user would make it: the
//! control on Samsung Settings' own page is pressed through UI Automation, and only what the registry then says counts.

use crate::ffi::{filled, wide};
use crate::files::Apartment;
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::core::{w, Interface, BOOL, HSTRING, PCWSTR};
use windows::Win32::Foundation::{CloseHandle, COLORREF, HWND, LPARAM, WPARAM};
use windows::Win32::System::Com::{CoCreateInstance, CLSCTX_INPROC_SERVER};
use windows::Win32::System::Registry::{RegGetValueW, HKEY_LOCAL_MACHINE, REG_VALUE_TYPE, RRF_RT_REG_DWORD, RRF_RT_REG_SZ, RRF_SUBKEY_WOW6464KEY};
use windows::Win32::System::Threading::{OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::Accessibility::{
    CUIAutomation, IUIAutomation, IUIAutomationElement, IUIAutomationRangeValuePattern, IUIAutomationSelectionItemPattern, IUIAutomationTogglePattern,
    ToggleState_On, TreeScope_Descendants, UIA_RadioButtonControlTypeId, UIA_RangeValuePatternId, UIA_SelectionItemPatternId, UIA_TextControlTypeId,
    UIA_TogglePatternId,
};
use windows::Win32::UI::Shell::{SHLoadIndirectString, ShellExecuteW};
use windows::Win32::UI::WindowsAndMessaging::{
    EnumWindows, GetClassNameW, GetForegroundWindow, GetWindowLongPtrW, GetWindowThreadProcessId, IsWindow, IsWindowVisible, PostMessageW,
    SetForegroundWindow, SetLayeredWindowAttributes, SetWindowLongPtrW, GWL_EXSTYLE, LWA_ALPHA, SW_SHOWNORMAL, WM_CLOSE, WS_EX_LAYERED,
    WS_EX_TRANSPARENT,
};

const PERFORMANCE: PCWSTR = w!("SOFTWARE\\Samsung\\SamsungSettings\\ModulePerformance");
const PROTECT: PCWSTR = w!("SOFTWARE\\Samsung\\SamsungSettings\\ModuleProtectBattery");
/// The radio buttons of the performance page, by the service's mode number (6 is high performance with the fan at most).
const MODES: [&str; 4] = ["FanOff", "LowNoise", "Optimize", "HighPerf"];

/// DWORD or a number kept as text: the service has written both.
fn number(key: PCWSTR, name: PCWSTR) -> Option<i32> {
    let mut buffer = [0u16; 32];
    let mut size = core::mem::size_of_val(&buffer) as u32;
    let mut kind = REG_VALUE_TYPE::default();
    let flags = RRF_RT_REG_DWORD | RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY;
    unsafe { RegGetValueW(HKEY_LOCAL_MACHINE, key, name, flags, Some(&mut kind), Some(buffer.as_mut_ptr() as *mut _), Some(&mut size)) }.ok().ok()?;
    if kind.0 == 4 {
        return Some((buffer[0] as u32 | (buffer[1] as u32) << 16) as i32);
    }
    filled(&buffer).trim().parse().ok()
}

#[repr(C)]
#[derive(Clone, Copy, Default, PartialEq, Debug)]
pub struct Protect {
    pub supported: bool,
    pub on: bool,
    /// The limit can be chosen (50 to 90 %).
    pub adjustable: bool,
    pub limit: i32,
}

/// As Samsung Settings itself reads it: anything outside 50 to 90 counts as 80.
fn valid(percent: i32) -> i32 {
    if (50..=90).contains(&percent) { percent } else { 80 }
}

fn protect() -> Protect {
    if number(PROTECT, w!("Support")) != Some(1) {
        return Protect::default();
    }
    Protect {
        supported: true,
        on: number(PROTECT, w!("OnOff")) == Some(1),
        adjustable: number(PROTECT, w!("SupportExtand")) == Some(1),
        limit: valid(number(PROTECT, w!("Value")).unwrap_or(80)),
    }
}

/// For drawing: read again after three seconds.
pub fn protect_recent() -> Protect {
    static KEPT: Mutex<Option<(Instant, Protect)>> = Mutex::new(None);
    let mut kept = KEPT.lock().unwrap_or_else(|broken| broken.into_inner());
    match *kept {
        Some((at, value)) if at.elapsed() < Duration::from_secs(3) => value,
        _ => {
            let value = protect();
            *kept = Some((Instant::now(), value));
            value
        }
    }
}

#[no_mangle]
pub extern "C" fn otb_protect_read() -> Protect {
    protect()
}

const DONE: i32 = 0;
const NO_APP: i32 = 1;
const NO_CONTROL: i32 = 2;
const NOT_TAKEN: i32 = 3;
const NOT_SUPPORTED: i32 = 4;

fn package(window: HWND) -> Option<String> {
    unsafe {
        let mut id = 0;
        GetWindowThreadProcessId(window, Some(&mut id));
        let process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, id).ok()?;
        let mut path = [0u16; 1024];
        let mut length = path.len() as u32;
        let read = QueryFullProcessImageNameW(process, PROCESS_NAME_WIN32, windows::core::PWSTR(path.as_mut_ptr()), &mut length);
        let _ = CloseHandle(process);
        read.ok()?;
        package_in(&String::from_utf16_lossy(&path[..length as usize]))
    }
}

/// The package's full name when `path` is Samsung Settings from its installed package.
fn package_in(path: &str) -> Option<String> {
    let mut parts = path.rsplit('\\');
    let file = parts.next()?;
    let folder = parts.next()?;
    let above = parts.next()?;
    (file.eq_ignore_ascii_case("SamsungSettingsHost.exe") && above.eq_ignore_ascii_case("WindowsApps") && folder.starts_with("SAMSUNGELECTRONICSCO.LTD.SamsungSettings"))
        .then(|| folder.to_string())
}

fn samsung_windows() -> Vec<(HWND, String)> {
    unsafe extern "system" fn each(window: HWND, found: LPARAM) -> BOOL {
        let mut class = [0u16; 64];
        let length = GetClassNameW(window, &mut class) as usize;
        if IsWindowVisible(window).as_bool() && String::from_utf16_lossy(&class[..length]) == "WinUIDesktopWin32WindowClass" {
            if let Some(name) = package(window) {
                (*(found.0 as *mut Vec<(HWND, String)>)).push((window, name));
            }
        }
        true.into()
    }
    let mut found = Vec::new();
    let _ = unsafe { EnumWindows(Some(each), LPARAM(&mut found as *mut _ as isize)) };
    found
}

/// The windows Samsung Settings opened for this change: kept out of sight, closed at the end. One the user had open
/// already is used as it is and stays.
struct Visit {
    before: Vec<HWND>,
    opened: Vec<HWND>,
    front: HWND,
}

impl Visit {
    fn windows(&mut self) -> Vec<(HWND, String)> {
        let all = samsung_windows();
        for (window, _) in &all {
            if !self.before.contains(window) && !self.opened.contains(window) {
                unsafe {
                    let style = GetWindowLongPtrW(*window, GWL_EXSTYLE);
                    SetWindowLongPtrW(*window, GWL_EXSTYLE, style | (WS_EX_LAYERED.0 | WS_EX_TRANSPARENT.0) as isize);
                    let _ = SetLayeredWindowAttributes(*window, COLORREF(0), 0, LWA_ALPHA);
                    let _ = SetForegroundWindow(self.front);
                }
                self.opened.push(*window);
            }
        }
        all
    }
}

impl Drop for Visit {
    fn drop(&mut self) {
        for window in &self.opened {
            let _ = unsafe { PostMessageW(Some(*window), WM_CLOSE, WPARAM(0), LPARAM(0)) };
        }
        let until = Instant::now() + Duration::from_secs(2);
        while Instant::now() < until && self.opened.iter().any(|window| unsafe { IsWindow(Some(*window)) }.as_bool()) {
            std::thread::sleep(Duration::from_millis(50));
        }
        // One that stays must be seen again.
        for window in &self.opened {
            unsafe {
                if IsWindow(Some(*window)).as_bool() {
                    let style = GetWindowLongPtrW(*window, GWL_EXSTYLE);
                    SetWindowLongPtrW(*window, GWL_EXSTYLE, style & !((WS_EX_LAYERED.0 | WS_EX_TRANSPARENT.0) as isize));
                }
            }
        }
    }
}

struct Seen {
    element: IUIAutomationElement,
    id: String,
    name: String,
    kind: i32,
}

/// The page's elements in the order they stand on it.
fn page(automation: &IUIAutomation, window: HWND) -> Vec<Seen> {
    unsafe {
        let Ok(all) = automation
            .ElementFromHandle(window)
            .and_then(|root| root.FindAll(TreeScope_Descendants, &automation.CreateTrueCondition()?))
        else {
            return Vec::new();
        };
        (0..all.Length().unwrap_or(0))
            .filter_map(|i| {
                let element = all.GetElement(i).ok()?;
                Some(Seen {
                    id: element.CurrentAutomationId().unwrap_or_default().to_string(),
                    name: element.CurrentName().unwrap_or_default().to_string(),
                    kind: element.CurrentControlType().map(|kind| kind.0).unwrap_or(0),
                    element,
                })
            })
            .collect()
    }
}

fn pattern<T: Interface>(seen: &Seen, id: windows::Win32::UI::Accessibility::UIA_PATTERN_ID) -> Option<T> {
    unsafe { seen.element.GetCurrentPatternAs(id) }.ok()
}

/// Samsung Settings' own word for a page, in the language it shows.
fn words(package: &str, key: &str) -> String {
    let source = wide(&format!("@{{{package}?ms-resource://{}/ExtensionCommon/Resources/{key}}}", package.split('_').next().unwrap_or(package)));
    let mut text = [0u16; 256];
    match unsafe { SHLoadIndirectString(PCWSTR(source.as_ptr()), &mut text, None) } {
        Ok(()) => filled(&text),
        Err(_) => String::new(),
    }
}

/// Which of the page's switches is the battery protection's: named so, or the first below that heading, or the last
/// above the limit's slider. Entries are (is a switch, is the slider, text).
fn switch_at(rows: &[(bool, bool, &str)], title: &str) -> Option<usize> {
    if !title.is_empty() {
        if let Some(named) = rows.iter().position(|row| row.0 && row.2.contains(title)) {
            return Some(named);
        }
    }
    if let Some(slider) = rows.iter().position(|row| row.1) {
        return rows[..slider].iter().rposition(|row| row.0);
    }
    let heading = rows.iter().rposition(|row| !title.is_empty() && !row.0 && row.2 == title)?;
    rows[heading..].iter().position(|row| row.0).map(|at| heading + at)
}

fn eventually(limit: Duration, done: impl Fn() -> bool) -> bool {
    let until = Instant::now() + limit;
    loop {
        if done() {
            return true;
        }
        if Instant::now() >= until {
            return false;
        }
        std::thread::sleep(Duration::from_millis(80));
    }
}

const TAKEN: Duration = Duration::from_secs(4);

fn press_mode(rows: &[Seen], mode: i32) -> Option<i32> {
    let wanted = MODES[mode as usize];
    // The name may stand on the button or on the row around it.
    let button = rows.iter().position(|row| row.id == wanted).and_then(|at| {
        rows[at..].iter().take_while(|row| row.id == wanted || !MODES.contains(&row.id.as_str())).find(|row| row.kind == UIA_RadioButtonControlTypeId.0)
    })?;
    unsafe { pattern::<IUIAutomationSelectionItemPattern>(button, UIA_SelectionItemPatternId)?.Select() }.ok()?;
    let taken = || matches!(number(PERFORMANCE, w!("Value")), Some(now) if now == mode || (mode == 3 && now == 6));
    Some(if eventually(TAKEN, taken) { DONE } else { NOT_TAKEN })
}

fn press_protect(rows: &[Seen], title: &str, on: bool) -> Option<i32> {
    let marks: Vec<_> = rows
        .iter()
        .map(|row| {
            let text = row.kind == UIA_TextControlTypeId.0;
            (!text && pattern::<IUIAutomationTogglePattern>(row, UIA_TogglePatternId).is_some(), is_limit(row), row.name.as_str())
        })
        .collect();
    let toggle: IUIAutomationTogglePattern = pattern(&rows[switch_at(&marks, title)?], UIA_TogglePatternId)?;
    // A switch that does not stand as the registry says is another one.
    if (unsafe { toggle.CurrentToggleState() }.ok()? == ToggleState_On) == on {
        return None;
    }
    unsafe { toggle.Toggle() }.ok()?;
    if eventually(TAKEN, || protect().on == on) {
        return Some(DONE);
    }
    let _ = unsafe { toggle.Toggle() };
    Some(NOT_TAKEN)
}

fn is_limit(row: &Seen) -> bool {
    row.id == "BatteryChargePercentLevelBar" || row.id == "LevelBar"
}

fn press_limit(rows: &[Seen], percent: i32) -> Option<i32> {
    let bar: IUIAutomationRangeValuePattern = pattern(rows.iter().find(|row| is_limit(row))?, UIA_RangeValuePatternId)?;
    // Five steps, 0 for 50 % to 4 for 90 %; another scale is not this bar.
    if unsafe { (bar.CurrentMinimum().ok()?, bar.CurrentMaximum().ok()?) } != (0.0, 4.0) {
        return None;
    }
    unsafe { bar.SetValue(f64::from((percent - 50) / 10)) }.ok()?;
    Some(if eventually(TAKEN, || protect().limit == percent) { DONE } else { NOT_TAKEN })
}

/// Changes one thing on Samsung Settings' page and waits until it is in effect; blocks, for a worker. `what`: 0 the
/// performance mode (0 to 3), 1 battery protection (0 or 1), 2 its limit (50 to 90). 0 when done, else why not.
#[no_mangle]
pub extern "C" fn otb_samsung_apply(what: i32, value: i32) -> i32 {
    static ONE: Mutex<()> = Mutex::new(());
    let _one = ONE.lock().unwrap_or_else(|broken| broken.into_inner());
    let now = protect();
    let (address, fits, already) = match what {
        0 => ("samsungsettings15:-Go-PerformanceMode", (0..4).contains(&value) && number(PERFORMANCE, w!("Support")) == Some(1), false),
        1 => ("samsungsettings15:-Go-ProtectBattery", now.supported, now.on == (value != 0)),
        2 => ("samsungsettings15:-Go-ProtectBattery", now.supported && now.adjustable && (50..=90).contains(&value) && value % 10 == 0, now.limit == value),
        _ => return NOT_SUPPORTED,
    };
    if !fits {
        return NOT_SUPPORTED;
    }
    if already {
        return DONE;
    }
    let _com = Apartment::enter();
    let Ok(automation) = (unsafe { CoCreateInstance::<_, IUIAutomation>(&CUIAutomation, None, CLSCTX_INPROC_SERVER) }) else {
        return NO_CONTROL;
    };
    let mut visit = Visit { before: samsung_windows().into_iter().map(|found| found.0).collect(), opened: Vec::new(), front: unsafe { GetForegroundWindow() } };
    if unsafe { ShellExecuteW(None, w!("open"), &HSTRING::from(address), None, None, SW_SHOWNORMAL) }.0 as isize <= 32 {
        return NO_APP;
    }
    // Its first start takes several seconds.
    let until = Instant::now() + Duration::from_secs(20);
    let mut shown: Option<Instant> = None;
    while Instant::now() < until {
        let windows = visit.windows();
        if !windows.is_empty() {
            let first = *shown.get_or_insert_with(Instant::now);
            for (window, package) in &windows {
                let rows = page(&automation, *window);
                let result = match what {
                    0 => press_mode(&rows, value),
                    1 => press_protect(&rows, &words(package, "DREAM_BAT_HEADER_BATTERY_PROTECTION"), value != 0),
                    _ => press_limit(&rows, value),
                };
                if let Some(result) = result {
                    return result;
                }
            }
            if first.elapsed() > Duration::from_secs(8) {
                return NO_CONTROL;
            }
            std::thread::sleep(Duration::from_millis(150));
        } else {
            std::thread::sleep(Duration::from_millis(25));
        }
    }
    if shown.is_some() { NO_CONTROL } else { NO_APP }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_limit_as_samsung_reads_it() {
        assert_eq!([50, 90, 85, 100, 0, -1].map(valid), [50, 90, 85, 80, 80, 80]);
    }

    #[test]
    fn only_the_installed_app() {
        let inside = r"C:\Program Files\WindowsApps\SAMSUNGELECTRONICSCO.LTD.SamsungSettings1.5_8.5.7.0_x64__3c1yjt4zspk6g\SamsungSettingsHost.exe";
        assert_eq!(package_in(inside).as_deref(), Some("SAMSUNGELECTRONICSCO.LTD.SamsungSettings1.5_8.5.7.0_x64__3c1yjt4zspk6g"));
        assert_eq!(package_in(r"C:\Temp\SamsungSettingsHost.exe"), None);
    }

    #[test]
    fn the_right_switch() {
        let title = "배터리 보호";
        // Another switch above, the heading as a text, the slider below.
        let page = [(false, false, "성능 모드"), (true, false, "최대 팬"), (false, false, title), (true, false, ""), (false, true, "")];
        assert_eq!(switch_at(&page, title), Some(3));
        // No slider: the first one below the heading, not the one after it.
        let fixed = [(true, false, "최대 팬"), (false, false, title), (true, false, ""), (false, false, "USB 충전"), (true, false, "")];
        assert_eq!(switch_at(&fixed, title), Some(2));
        assert_eq!(switch_at(&[(true, false, "배터리 보호 켜짐")], title), Some(0));
        // Nothing tells which: none is pressed.
        assert_eq!(switch_at(&[(true, false, "최대 팬")], title), None);
        assert_eq!(switch_at(&[(true, false, "최대 팬")], ""), None);
    }

    /// Run by hand where Samsung Settings is installed; OTB_SAMSUNG_PACKAGE is its package's full name.
    #[test]
    #[ignore]
    fn the_name_of_the_page() {
        let name = std::env::var("OTB_SAMSUNG_PACKAGE").unwrap();
        assert!(!words(&name, "DREAM_BAT_HEADER_BATTERY_PROTECTION").is_empty());
    }
}
