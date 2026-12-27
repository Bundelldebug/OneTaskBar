//! One app at a time, and an app that is asked to close really ends.
//!
//! A start is refused by who owns the name, not by whether it could be made: an app running as administrator, or a name
//! this user may not open, used to look like "nobody there", and a second app ran beside the first. A copy that is on its
//! way out (it has no control window any more) is waited for instead.

use crate::ffi::{slice, terminated};
use std::sync::atomic::{AtomicIsize, Ordering};
use std::time::{Duration, Instant};
use windows::core::{w, PCWSTR};
use windows::Win32::Foundation::{CloseHandle, LocalFree, HANDLE, HLOCAL, WAIT_ABANDONED, WAIT_OBJECT_0};
use windows::Win32::Security::Authorization::{ConvertStringSecurityDescriptorToSecurityDescriptorW, SDDL_REVISION_1};
use windows::Win32::Security::{PSECURITY_DESCRIPTOR, SECURITY_ATTRIBUTES};
use windows::Win32::System::Threading::{
    CreateMutexExW, GetCurrentProcess, ReleaseMutex, TerminateProcess, WaitForSingleObject, SYNCHRONIZATION_SYNCHRONIZE,
};
use windows::Win32::UI::WindowsAndMessaging::FindWindowW;

static OWNED: AtomicIsize = AtomicIsize::new(0);

/// The name, open to every start of this session whatever its rights: waiting for it is all that can be done with it.
fn open(name: PCWSTR) -> windows::core::Result<HANDLE> {
    unsafe {
        let mut descriptor = PSECURITY_DESCRIPTOR::default();
        let made = ConvertStringSecurityDescriptorToSecurityDescriptorW(
            w!("D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100000;;;WD)"),
            SDDL_REVISION_1,
            &mut descriptor,
            None,
        );
        let rights = SECURITY_ATTRIBUTES {
            nLength: size_of::<SECURITY_ATTRIBUTES>() as u32,
            lpSecurityDescriptor: descriptor.0,
            bInheritHandle: false.into(),
        };
        let handle = CreateMutexExW(made.is_ok().then_some(&rights as *const _), name, 0, SYNCHRONIZATION_SYNCHRONIZE.0);
        if !descriptor.0.is_null() {
            LocalFree(Some(HLOCAL(descriptor.0)));
        }
        handle
    }
}

fn claim(name: PCWSTR, wait: Duration, there: impl Fn() -> bool) -> Option<HANDLE> {
    // No name at all: somebody else's, so an app is there.
    let handle = open(name).ok()?;
    let began = Instant::now();
    loop {
        let state = unsafe { WaitForSingleObject(handle, 100) };
        if state == WAIT_OBJECT_0 || state == WAIT_ABANDONED {
            return Some(handle);
        }
        if there() || began.elapsed() >= wait {
            unsafe { _ = CloseHandle(handle) };
            return None;
        }
    }
}

/// True when this process is the app now. The thread that asks keeps the name until it gives it up or the process ends.
///
/// # Safety
/// The texts are valid for their lengths.
#[no_mangle]
pub unsafe extern "C" fn otb_single_claim(name: *const u16, name_len: usize, class: *const u16, class_len: usize, wait: u32) -> bool {
    let (name, class) = (terminated(slice(name, name_len)), terminated(slice(class, class_len)));
    let there = || unsafe { FindWindowW(PCWSTR(class.as_ptr()), None) }.is_ok();
    match claim(PCWSTR(name.as_ptr()), Duration::from_millis(wait.into()), there) {
        Some(handle) => {
            OWNED.store(handle.0 as isize, Ordering::Relaxed);
            true
        }
        None => false,
    }
}

/// Before another process is started in this one's place; from the thread that claimed.
#[no_mangle]
pub extern "C" fn otb_single_release() {
    let handle = OWNED.swap(0, Ordering::Relaxed);
    if handle != 0 {
        let handle = HANDLE(handle as *mut _);
        unsafe {
            _ = ReleaseMutex(handle);
            _ = CloseHandle(handle);
        }
    }
}

/// The app is closing: whatever a worker still waits for (another program that does not answer), the process is gone
/// after `milliseconds`. The guard gives the taskbar back if that was not reached.
#[no_mangle]
pub extern "C" fn otb_exit_within(milliseconds: u32, code: i32) {
    _ = std::thread::Builder::new().stack_size(64 * 1024).spawn(move || {
        std::thread::sleep(Duration::from_millis(milliseconds.into()));
        unsafe { _ = TerminateProcess(GetCurrentProcess(), code as u32) };
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use windows::Win32::System::Threading::CreateMutexW;

    const SHORT: Duration = Duration::from_millis(400);

    #[test]
    fn many_starts_one_app() {
        const NAME: PCWSTR = w!("Local\\OneTaskBar.Test.Many");
        let (told, heard) = std::sync::mpsc::channel();
        let threads: Vec<_> = (0..8)
            .map(|_| {
                let told = told.clone();
                std::thread::spawn(move || {
                    let mine = claim(NAME, SHORT, || false);
                    told.send(mine.is_some()).unwrap();
                    // The app lives on while the others look.
                    std::thread::sleep(Duration::from_millis(900));
                    let _ = mine;
                })
            })
            .collect();
        assert_eq!((0..8).filter(|_| heard.recv().unwrap()).count(), 1);
        threads.into_iter().for_each(|thread| thread.join().unwrap());
    }

    #[test]
    fn a_name_that_may_not_be_opened_is_an_app() {
        unsafe {
            let name = w!("Local\\OneTaskBar.Test.Denied");
            let mut descriptor = PSECURITY_DESCRIPTOR::default();
            ConvertStringSecurityDescriptorToSecurityDescriptorW(w!("D:(A;;GA;;;SY)"), SDDL_REVISION_1, &mut descriptor, None).unwrap();
            let rights = SECURITY_ATTRIBUTES { nLength: size_of::<SECURITY_ATTRIBUTES>() as u32, lpSecurityDescriptor: descriptor.0, bInheritHandle: false.into() };
            let other = CreateMutexW(Some(&rights), true, name).unwrap();
            // What the app asked before: an error that is not "already exists", taken for "nobody there".
            let before = CreateMutexW(None, true, name).unwrap_err();
            assert_eq!(before.code(), windows::Win32::Foundation::ERROR_ACCESS_DENIED.to_hresult());
            assert!(claim(name, SHORT, || false).is_none());
            _ = CloseHandle(other);
        }
    }

    #[test]
    fn one_on_its_way_out_is_waited_for() {
        const NAME: PCWSTR = w!("Local\\OneTaskBar.Test.Leaving");
        let (told, heard) = std::sync::mpsc::channel();
        let old = std::thread::spawn(move || {
            let mine = claim(NAME, SHORT, || false).unwrap();
            told.send(()).unwrap();
            std::thread::sleep(Duration::from_millis(500));
            unsafe { ReleaseMutex(mine).unwrap() };
        });
        heard.recv().unwrap();
        let began = Instant::now();
        assert!(claim(NAME, Duration::from_secs(5), || true).is_none());
        assert!(began.elapsed() < Duration::from_millis(300));
        assert!(claim(NAME, Duration::from_secs(5), || false).is_some());
        old.join().unwrap();
    }
}
