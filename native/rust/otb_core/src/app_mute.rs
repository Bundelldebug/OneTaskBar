//! The sound of one app, by its program's file name in small letters ("chrome.exe"): every session it has on the default
//! output. The sessions are read on a worker thread; what was read last is kept for the dock's painting.

use crate::ffi::{filled, say, string};
use crate::files::aside;
use crate::pick::tell;
use std::collections::BTreeMap;
use std::sync::{mpsc, Mutex, MutexGuard, PoisonError};
use std::time::Duration;
use windows::core::{Interface, Owned, Result, PWSTR};
use windows::Win32::Foundation::{HANDLE, POINT};
use windows::Win32::Media::Audio::{
    eMultimedia, eRender, IAudioSessionControl2, IAudioSessionManager2, IMMDeviceEnumerator, ISimpleAudioVolume, MMDeviceEnumerator,
};
use windows::Win32::System::Com::{CoCreateInstance, CoInitializeEx, CoUninitialize, CLSCTX_ALL, CLSCTX_INPROC_SERVER, COINIT_MULTITHREADED};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::System::Threading::{OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::WindowsAndMessaging::GetCursorPos;

#[derive(Default)]
struct Known {
    muted: BTreeMap<String, bool>, // the programs with a session; true when all of it is muted
    read: u64,
    reading: bool,
}

static KNOWN: Mutex<Known> = Mutex::new(Known { muted: BTreeMap::new(), read: 0, reading: false });

fn known() -> MutexGuard<'static, Known> {
    KNOWN.lock().unwrap_or_else(PoisonError::into_inner)
}

fn program(process: u32) -> Option<String> {
    let mut path = [0u16; 1024];
    let mut size = path.len() as u32;
    unsafe {
        let handle: Owned<HANDLE> = Owned::new(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?);
        QueryFullProcessImageNameW(*handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut size).ok()?;
    }
    Some(filled(&path).rsplit(['\\', '/']).next()?.to_lowercase())
}

/// Every session of the default output with its program.
fn sessions() -> Result<Vec<(String, ISimpleAudioVolume)>> {
    unsafe {
        let devices: IMMDeviceEnumerator = CoCreateInstance(&MMDeviceEnumerator, None, CLSCTX_INPROC_SERVER)?;
        let manager: IAudioSessionManager2 = devices.GetDefaultAudioEndpoint(eRender, eMultimedia)?.Activate(CLSCTX_ALL, None)?;
        let all = manager.GetSessionEnumerator()?;
        let mut found = Vec::new();
        for i in 0..all.GetCount()? {
            let one = (|| -> Option<_> {
                let control: IAudioSessionControl2 = all.GetSession(i).ok()?.cast().ok()?;
                Some((program(control.GetProcessId().ok().filter(|id| *id != 0)?)?, control.cast().ok()?))
            })();
            found.extend(one);
        }
        Ok(found)
    }
}

fn silent(volume: &ISimpleAudioVolume) -> bool {
    unsafe { volume.GetMute() }.is_ok_and(|muted| muted.as_bool())
}

/// On a worker thread. `flip` names the program to mute, or to give its sound back.
/// Only the periodic tick clears `known.reading` so ad-hoc look/toggle calls never race with the tick guard.
fn read(flip: Option<&str>, from_tick: bool) {
    unsafe {
        let com = CoInitializeEx(None, COINIT_MULTITHREADED).is_ok();
        let mut found = BTreeMap::new();
        {
            let all = sessions().unwrap_or_default();
            if let Some(name) = flip {
                let own: Vec<_> = all.iter().filter(|(program, _)| program == name).collect();
                let mute = !own.iter().all(|(_, volume)| silent(volume));
                for (_, volume) in own {
                    let _ = volume.SetMute(mute, core::ptr::null());
                }
            }
            for (program, volume) in all {
                let quiet = silent(&volume);
                found.entry(program).and_modify(|all| *all &= quiet).or_insert(quiet);
            }
        }
        if com {
            CoUninitialize();
        }
        let mut known = known();
        known.muted = found;
        known.read = GetTickCount64();
        if from_tick {
            known.reading = false;
        }
    }
}

/// Reads now and answers, waiting this long at most (the app menu): 0 no sound session, 1 heard, 2 muted.
///
/// # Safety
/// `name` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_mute_look(name: *const u16, len: usize, wait: u32) -> i32 {
    let name = string(name, len);
    let (done, ready) = mpsc::channel();
    let started = !name.is_empty()
        && aside("app sounds", move || {
            read(None, false);
            let _ = done.send(());
        });
    if !started || ready.recv_timeout(Duration::from_millis(wait.into())).is_err() {
        return 0;
    }
    known().muted.get(&name).map_or(0, |muted| 1 + i32::from(*muted))
}

/// Mutes the app, or gives its sound back, without changing its volume.
///
/// # Safety
/// `name` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_mute_toggle(name: *const u16, len: usize) {
    let name = string(name, len);
    if !name.is_empty() {
        aside("app sound", move || read(Some(&name), false));
    }
}

fn stepped(level: f32, steps: i32) -> f32 {
    // On whole fives, whatever it was before.
    ((level * 20.).round() as i32 + steps).clamp(0, 20) as f32 / 20.
}

/// The new level of the app's sessions; none without one.
fn turn(name: &str, steps: i32) -> Option<f32> {
    // Fast turns come one after the other.
    static ONE: Mutex<()> = Mutex::new(());
    let _one = ONE.lock().unwrap_or_else(PoisonError::into_inner);
    let com = unsafe { CoInitializeEx(None, COINIT_MULTITHREADED) }.is_ok();
    let own: Vec<_> = sessions().unwrap_or_default().into_iter().filter(|(program, _)| program == name).map(|(_, volume)| volume).collect();
    // The loudest decides, and all follow it.
    let level = own.iter().filter_map(|volume| unsafe { volume.GetMasterVolume() }.ok()).reduce(f32::max).map(|before| stepped(before, steps));
    if let Some(level) = level {
        for volume in &own {
            unsafe {
                let _ = volume.SetMasterVolume(level, core::ptr::null());
                if steps > 0 {
                    let _ = volume.SetMute(false, core::ptr::null());
                }
            }
        }
    }
    drop(own);
    if com {
        unsafe { CoUninitialize() };
    }
    level
}

/// Turns the app's own volume by `steps` of five hundredths and says what it is now; up gives a muted app its sound back.
/// `shown` is how the app is called.
///
/// # Safety
/// The texts hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_app_volume_step(name: *const u16, len: usize, shown: *const u16, shown_len: usize, steps: i32, lang: i32) {
    let (name, shown) = (string(name, len), string(shown, shown_len));
    if name.is_empty() || steps == 0 {
        return;
    }
    aside("app volume", move || {
        let level = turn(&name, steps);
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        match level {
            Some(level) => tell(&format!("{shown} {} {:.0}%", say(lang, ["음량", "volume", "音量", "音量"]), level * 100.), Some(0x3478FD), near, 900),
            None => tell(&format!("{shown} · {}", say(lang, ["지금은 소리를 내지 않습니다", "not playing any sound", "今は音を出していません", "当前没有声音"])), Some(0x7A828C), near, 900),
        }
    });
}

/// As read last. No device is touched.
///
/// # Safety
/// `name` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_mute_is(name: *const u16, len: usize) -> bool {
    // A window whose program cannot be read has no name, and nothing to say about its sound.
    if len == 0 {
        return false;
    }
    let known = known();
    // Nearly always nothing is muted: then no name is made for the question.
    known.muted.values().any(|muted| *muted) && known.muted.get(&string(name, len)).is_some_and(|muted| *muted)
}

/// Reads again when due: every 10 s while an app is muted, else every minute (another program can mute one too).
#[no_mangle]
pub extern "C" fn otb_mute_tick() {
    {
        let mut known = known();
        let now = unsafe { GetTickCount64() };
        let every = if known.muted.values().any(|muted| *muted) { 10_000 } else { 60_000 };
        if known.reading || (known.read != 0 && now.saturating_sub(known.read) < every) {
            return;
        }
        known.reading = true;
        known.read = now;
    }
    if !aside("app sounds", || read(None, true)) {
        known().reading = false;
    }
}

/// A check's own answer instead of the devices'.
///
/// # Safety
/// `name` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_mute_probe(name: *const u16, len: usize, muted: bool) {
    let mut known = known();
    known.muted.insert(string(name, len), muted);
    known.read = GetTickCount64();
}

#[cfg(test)]
mod tests {
    use super::stepped;

    #[test]
    fn whole_steps() {
        assert_eq!((stepped(1., 1), stepped(0.52, 1), stepped(0.52, -1), stepped(0.03, -2)), (1., 0.55, 0.45, 0.));
    }
}
