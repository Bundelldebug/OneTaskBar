//! Every microphone at once, muted or not, for all programs. Windows keeps the setting; what was read last is kept here
//! for the quick settings.

use crate::ffi::say;
use crate::files::{aside, Apartment};
use crate::pick::tell;
use std::sync::atomic::{AtomicI32, Ordering};
use std::sync::Mutex;
use windows::core::Result;
use windows::Win32::Foundation::POINT;
use windows::Win32::Media::Audio::Endpoints::IAudioEndpointVolume;
use windows::Win32::Media::Audio::{eCapture, IMMDeviceEnumerator, MMDeviceEnumerator, DEVICE_STATE_ACTIVE};
use windows::Win32::System::Com::{CoCreateInstance, CLSCTX_ALL, CLSCTX_INPROC_SERVER};
use windows::Win32::UI::WindowsAndMessaging::GetCursorPos;

/// -1 without a microphone or before the first look, 0 open, 1 all muted.
static KNOWN: AtomicI32 = AtomicI32::new(-1);
/// One change after the other.
static WORK: Mutex<()> = Mutex::new(());

fn all() -> Result<Vec<IAudioEndpointVolume>> {
    unsafe {
        let devices: IMMDeviceEnumerator = CoCreateInstance(&MMDeviceEnumerator, None, CLSCTX_INPROC_SERVER)?;
        let list = devices.EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE)?;
        // One that is just being taken away is left out.
        Ok((0..list.GetCount()?).filter_map(|i| list.Item(i).ok()?.Activate(CLSCTX_ALL, None).ok()).collect())
    }
}

fn state(found: &[IAudioEndpointVolume]) -> i32 {
    if found.is_empty() {
        return -1;
    }
    found.iter().all(|one| unsafe { one.GetMute() }.is_ok_and(|muted| muted.as_bool())).into()
}

fn work(wanted: Option<bool>) -> i32 {
    let _one = WORK.lock().unwrap_or_else(|broken| broken.into_inner());
    let _com = Apartment::enter();
    let found = all().unwrap_or_default();
    if let Some(muted) = wanted {
        for one in &found {
            let _ = unsafe { one.SetMute(muted, core::ptr::null()) };
        }
    }
    let now = state(&found);
    KNOWN.store(now, Ordering::Release);
    now
}

/// As read last.
#[no_mangle]
pub extern "C" fn otb_microphone() -> i32 {
    KNOWN.load(Ordering::Acquire)
}

#[no_mangle]
pub extern "C" fn otb_microphone_look() {
    aside("microphones", || {
        work(None);
    });
}

/// Mutes all, or opens all when all are muted, and says which.
#[no_mangle]
pub extern "C" fn otb_microphone_toggle(lang: i32) {
    let wanted = KNOWN.load(Ordering::Acquire) != 1;
    if KNOWN.load(Ordering::Acquire) >= 0 {
        // The quick settings show it at once; the devices are asked right after.
        KNOWN.store(wanted.into(), Ordering::Release);
    }
    aside("microphones", move || {
        let now = work(Some(wanted));
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        let (words, colour) = match now {
            -1 => (["연결된 마이크가 없습니다", "No microphone connected", "マイクが接続されていません", "没有连接麦克风"], 0x7A828C),
            0 => (["마이크 켜짐", "Microphones on", "マイク オン", "麦克风已开启"], 0x34C759),
            _ => (["모든 마이크 꺼짐", "All microphones off", "すべてのマイク オフ", "所有麦克风已关闭"], 0xFF6B5B),
        };
        tell(say(lang, words), Some(colour), near, 1200);
    });
}

#[cfg(test)]
mod tests {
    /// Reads only.
    #[test]
    fn looks() {
        assert!((-1..=1).contains(&super::work(None)));
    }
}
