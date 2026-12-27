//! What stands beside the number in the battery capsule: a bolt while it charges, a shield once the charger has nothing
//! more to do (full, or at the limit that protects the battery), the saving mark while Windows saves power on battery.

use crate::samsung;
use std::sync::atomic::{AtomicI32, AtomicU64, Ordering};
use std::sync::{Mutex, Once};
use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
use windows::Win32::System::Power::{
    CallNtPowerInformation, GetSystemPowerStatus, PowerRegisterForEffectivePowerModeNotifications, SystemBatteryState, EFFECTIVE_POWER_MODE,
    EFFECTIVE_POWER_MODE_V1, SYSTEM_BATTERY_STATE, SYSTEM_POWER_STATUS,
};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::UI::WindowsAndMessaging::{IsWindow, PostMessageW, PBT_APMPOWERSTATUSCHANGE, WM_POWERBROADCAST};

const NONE: i32 = 0;
const BOLT: i32 = 1;
const SHIELD: i32 = 2;
const SAVING: i32 = 3;

/// EFFECTIVE_POWER_MODE as told last: 0 energy saver, 1 best power efficiency, 2 balanced and up.
static MODE: AtomicI32 = AtomicI32::new(2);
/// Since when the charger is connected and the battery neither fills nor drains; 0 when it does.
static RESTING: AtomicU64 = AtomicU64::new(0);
/// The windows that draw a capsule; told when the mode changes.
static WINDOWS: Mutex<Vec<isize>> = Mutex::new(Vec::new());
/// A check's own readings: -1 the PC's, else bit 0 saving, bits 1.. the limit in percent.
static PROBE: AtomicI32 = AtomicI32::new(-1);

/// Charging is held for a moment after plugging in; only a longer rest is a limit.
const REST: u64 = 8000;

fn choose(level: i32, plugged: bool, limit: Option<i32>, rested: bool, saving: bool) -> i32 {
    if level < 0 {
        return if plugged { BOLT } else { NONE };
    }
    if plugged {
        return if level >= 100 || limit.is_some_and(|limit| level >= limit) || rested { SHIELD } else { BOLT };
    }
    if saving { SAVING } else { NONE }
}

unsafe extern "system" fn changed(mode: EFFECTIVE_POWER_MODE, _: *const core::ffi::c_void) {
    MODE.store(mode.0, Ordering::Release);
    let mut windows = WINDOWS.lock().unwrap_or_else(|broken| broken.into_inner());
    windows.retain(|window| IsWindow(Some(HWND(*window as _))).as_bool());
    for window in windows.iter() {
        let _ = PostMessageW(Some(HWND(*window as _)), WM_POWERBROADCAST, WPARAM(PBT_APMPOWERSTATUSCHANGE as usize), LPARAM(0));
    }
}

fn watch() {
    static ONCE: Once = Once::new();
    ONCE.call_once(|| {
        let mut kept = core::ptr::null_mut();
        // Windows calls once right away, then at every change; nothing polls.
        let _ = unsafe { PowerRegisterForEffectivePowerModeNotifications(EFFECTIVE_POWER_MODE_V1, Some(changed), None, &mut kept) };
    });
}

/// `window` is sent WM_POWERBROADCAST when saving power begins or ends.
#[no_mangle]
pub extern "C" fn otb_battery_watch(window: HWND) {
    {
        let mut windows = WINDOWS.lock().unwrap_or_else(|broken| broken.into_inner());
        if !windows.contains(&(window.0 as isize)) {
            windows.push(window.0 as isize);
        }
    }
    watch();
}

fn saver() -> bool {
    let mut power = SYSTEM_POWER_STATUS::default();
    unsafe { GetSystemPowerStatus(&mut power) }.is_ok() && power.SystemStatusFlag == 1
}

fn rested() -> bool {
    let mut state = SYSTEM_BATTERY_STATE::default();
    let size = core::mem::size_of::<SYSTEM_BATTERY_STATE>() as u32;
    let read = unsafe { CallNtPowerInformation(SystemBatteryState, None, 0, Some(&mut state as *mut _ as *mut _), size) }.is_ok();
    if !read || !state.BatteryPresent || !state.AcOnLine || state.Charging || state.Discharging {
        RESTING.store(0, Ordering::Release);
        return false;
    }
    let now = unsafe { GetTickCount64() };
    let since = match RESTING.compare_exchange(0, now, Ordering::AcqRel, Ordering::Acquire) {
        Ok(_) => now,
        Err(earlier) => earlier,
    };
    now.saturating_sub(since) >= REST
}

/// 0 nothing, 1 the bolt, 2 the shield, 3 the saving mark, for a battery at `level` percent.
#[no_mangle]
pub extern "C" fn otb_battery_mark(level: i32, plugged: bool) -> i32 {
    let probe = PROBE.load(Ordering::Acquire);
    if probe >= 0 {
        return choose(level, plugged, Some(probe >> 1).filter(|limit| *limit > 0), false, probe & 1 == 1);
    }
    if level < 0 {
        return choose(level, plugged, None, false, false);
    }
    if plugged {
        let protect = samsung::protect_recent();
        return choose(level, true, (protect.supported && protect.on).then_some(protect.limit), rested(), false);
    }
    RESTING.store(0, Ordering::Release);
    watch();
    choose(level, false, None, false, saver() || MODE.load(Ordering::Acquire) <= 1)
}

/// For a check: readings of its own (`limit` 0 for none), or the PC's again with `limit` -1.
#[no_mangle]
pub extern "C" fn otb_battery_probe(saving: bool, limit: i32) {
    PROBE.store(if limit < 0 { -1 } else { limit << 1 | i32::from(saving) }, Ordering::Release);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_mark() {
        assert_eq!(choose(60, true, None, false, false), BOLT);
        assert_eq!(choose(100, true, None, false, false), SHIELD);
        assert_eq!(choose(80, true, Some(80), false, false), SHIELD);
        assert_eq!(choose(79, true, Some(80), false, false), BOLT);
        // Another maker's limit: the charger is in and the battery has rested.
        assert_eq!(choose(78, true, None, true, false), SHIELD);
        // Saving power never replaces the bolt or the shield.
        assert_eq!(choose(60, true, None, false, true), BOLT);
        assert_eq!(choose(60, false, None, false, true), SAVING);
        assert_eq!(choose(100, false, Some(80), false, false), NONE);
    }
}
