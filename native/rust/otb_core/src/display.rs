//! Whether anybody can see the screen: decoration stands still while every display is off.

use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::Once;
use windows::core::GUID;
use windows::Win32::Foundation::{HANDLE, LPARAM, WPARAM};
use windows::Win32::System::Power::{
    PowerSettingRegisterNotification, DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS, POWERBROADCAST_SETTING,
};
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::WindowsAndMessaging::{PostThreadMessageW, DEVICE_NOTIFY_CALLBACK, PBT_POWERSETTINGCHANGE, WM_NULL};

/// GUID_CONSOLE_DISPLAY_STATE: 0 off, 1 on, 2 dimmed.
const CONSOLE_DISPLAY_STATE: GUID = GUID::from_u128(0x6fe69556_704a_47a0_8f24_c28d936fda47);

static ON: AtomicBool = AtomicBool::new(true);
static THREAD: AtomicU32 = AtomicU32::new(0);

fn tell(on: bool) {
    if ON.swap(on, Ordering::AcqRel) != on {
        // The waiting message loop looks again.
        unsafe { _ = PostThreadMessageW(THREAD.load(Ordering::Acquire), WM_NULL, WPARAM(0), LPARAM(0)) };
    }
}

unsafe extern "system" fn changed(_: *const c_void, kind: u32, setting: *const c_void) -> u32 {
    if kind == PBT_POWERSETTINGCHANGE && !setting.is_null() {
        let setting = setting as *const POWERBROADCAST_SETTING;
        if (*setting).PowerSetting == CONSOLE_DISPLAY_STATE && (*setting).DataLength >= 1 {
            tell((*setting).Data[0] != 0);
        }
    }
    0
}

/// From the thread whose message loop draws: it gets an empty message when the displays go off or come back.
#[no_mangle]
pub extern "C" fn otb_display_watch() {
    static ONCE: Once = Once::new();
    THREAD.store(unsafe { GetCurrentThreadId() }, Ordering::Release);
    ONCE.call_once(|| {
        // Both live as long as the process; Windows calls once right away, then at every change.
        let ask = Box::leak(Box::new(DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS { Callback: Some(changed), Context: core::ptr::null_mut() }));
        let mut kept = core::ptr::null_mut();
        _ = unsafe { PowerSettingRegisterNotification(&CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_CALLBACK, HANDLE(ask as *mut _ as *mut c_void), &mut kept) };
    });
}

#[no_mangle]
pub extern "C" fn otb_display_on() -> bool {
    ON.load(Ordering::Acquire)
}

/// A check: as if the displays went off or came back.
#[no_mangle]
pub extern "C" fn otb_display_probe(on: bool) {
    tell(on);
}
