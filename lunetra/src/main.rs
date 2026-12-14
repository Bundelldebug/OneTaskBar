#![windows_subsystem = "windows"]
mod app;
mod brightness;
mod catalog;
mod clipboard;
mod devices;
mod edges;
mod focus;
mod guard;
mod host;
mod icons;
mod inbox;
mod live;
mod media;
mod model;
mod motion;
mod personalize;
mod preview;
mod services;
mod shell;
mod sound;
mod updates;
mod wireless;
use std::{path::PathBuf, ptr::null_mut};
use windows_sys::Win32::{
    Foundation::*,
    System::{Com::*, Threading::*},
    UI::{HiDpi::*, WindowsAndMessaging::*},
};

fn error(msg: &str) {
    unsafe {
        MessageBoxW(
            null_mut(),
            shell::wide(msg).as_ptr(),
            shell::wide("Lunetra").as_ptr(),
            MB_ICONERROR | MB_OK,
        );
    }
}

fn main() {
    let mode = std::env::args().nth(1);
    if matches!(
        mode.as_deref(),
        Some("--restore-helper" | "--fixture-helper")
    ) {
        guard::child(mode.as_deref() == Some("--fixture-helper"));
        return;
    }
    let verify = std::env::args().nth(1).as_deref() == Some("--verify");
    unsafe {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        CoInitializeEx(null_mut(), COINIT_APARTMENTTHREADED as u32);
        if !verify {
            let lock = CreateMutexW(
                null_mut(),
                0,
                shell::wide(r"Local\Lunetra.Desktop").as_ptr(),
            );
            if !lock.is_null() && GetLastError() == ERROR_ALREADY_EXISTS {
                let dock = FindWindowW(shell::wide(host::DOCK).as_ptr(), null_mut());
                if !dock.is_null() {
                    let mut pid = 0;
                    GetWindowThreadProcessId(dock, &mut pid);
                    AllowSetForegroundWindow(pid);
                    PostMessageW(dock, host::REOPEN, 0, 0);
                }
                return;
            }
        }
    }
    let dir = if verify {
        PathBuf::from("target/verification")
    } else {
        let Some(local) = std::env::var_os("LOCALAPPDATA") else {
            error("로컬 설정 폴더가 없습니다.");
            return;
        };
        PathBuf::from(local).join("Lunetra")
    };
    let result = app::run(dir.clone(), verify);
    if verify {
        let _ = std::fs::write(dir.join("result.txt"), format!("{result:?}"));
    }
    if let Err(e) = result {
        if !verify {
            error(&format!("{e:#}"));
        }
        std::process::exit(1);
    }
}
