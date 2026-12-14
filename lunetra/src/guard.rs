use std::{
    io::{Read, Write},
    os::windows::process::CommandExt,
    process::{Child, Command, Stdio},
    ptr::null_mut,
    sync::mpsc,
    time::Duration,
};
use windows_sys::{
    Win32::{Foundation::*, System::Threading::CREATE_NO_WINDOW, UI::WindowsAndMessaging::*},
    w,
};

const OWNER: *const u16 = w!("Lunetra.HiddenBy");
pub fn tray() -> HWND {
    unsafe { FindWindowW(w!("Shell_TrayWnd"), null_mut()) }
}

// Only restore a window this session actually hid. Never change the user's
// Explorer preferences or replace the login shell.
fn target(fixture: bool) -> HWND {
    if fixture {
        unsafe { FindWindowW(w!("Lunetra.GuardTest"), null_mut()) }
    } else {
        tray()
    }
}
fn restore(token: usize, fixture: bool) {
    unsafe {
        let hwnd = target(fixture);
        if !hwnd.is_null() && GetPropW(hwnd, OWNER) as usize == token {
            ShowWindowAsync(hwnd, SW_SHOWNOACTIVATE);
            RemovePropW(hwnd, OWNER);
        }
    }
}

fn hide(token: usize, fixture: bool) {
    unsafe {
        let hwnd = target(fixture);
        if hwnd.is_null() || IsWindowVisible(hwnd) == 0 {
            return;
        }
        if SetPropW(hwnd, OWNER, token as HANDLE) != 0 {
            ShowWindowAsync(hwnd, SW_HIDE);
        }
    }
}

fn supervise(rx: mpsc::Receiver<u8>, timeout: Duration, mut apply: impl FnMut(bool)) {
    // EOF also occurs if the parent crashes. A stalled UI stops the heartbeat.
    while let Ok(command) = rx.recv_timeout(timeout) {
        match command {
            b'H' => apply(true),
            b'S' => apply(false),
            _ => break,
        }
    }
    apply(false);
}

pub fn child(fixture: bool) {
    let token = std::process::id() as usize;
    let (tx, rx) = mpsc::channel();
    std::thread::spawn(move || {
        let mut input = std::io::stdin().lock();
        let mut buf = [0; 1];
        while input.read_exact(&mut buf).is_ok() {
            if tx.send(buf[0]).is_err() {
                break;
            }
        }
    });
    supervise(rx, Duration::from_secs(10), |hidden| {
        if hidden {
            hide(token, fixture)
        } else {
            restore(token, fixture)
        }
    });
}

pub struct Guard(Child, bool);
impl Guard {
    pub fn start(fixture: bool) -> std::io::Result<Self> {
        let process = Command::new(std::env::current_exe()?)
            .arg(if fixture {
                "--fixture-helper"
            } else {
                "--restore-helper"
            })
            .creation_flags(CREATE_NO_WINDOW)
            .stdin(Stdio::piped())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn()?;
        Ok(Self(process, fixture))
    }
    pub fn pulse(&mut self, visible: bool) -> bool {
        let healthy = self.0.try_wait().is_ok_and(|exit| exit.is_none());
        healthy
            && self
                .0
                .stdin
                .as_mut()
                .is_some_and(|pipe| pipe.write_all(if visible { b"S" } else { b"H" }).is_ok())
    }
}
impl Drop for Guard {
    fn drop(&mut self) {
        self.0.stdin.take();
        for _ in 0..25 {
            if self.0.try_wait().is_ok_and(|result| result.is_some()) {
                break;
            }
            std::thread::sleep(Duration::from_millis(10));
        }
        restore(self.0.id() as usize, self.1);
    }
}

pub fn verify() -> anyhow::Result<()> {
    use anyhow::ensure;
    fn wait_for(hwnd: HWND, wanted: bool) -> bool {
        let start = std::time::Instant::now();
        unsafe {
            while start.elapsed() < Duration::from_secs(3) {
                let mut msg = MSG::default();
                while PeekMessageW(&mut msg, null_mut(), 0, 0, PM_REMOVE) != 0 {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (IsWindowVisible(hwnd) != 0) == wanted {
                    return true;
                }
                std::thread::sleep(Duration::from_millis(10));
            }
        }
        false
    }
    // Off-screen, non-activating test window. The helper cannot target Explorer in fixture mode.
    unsafe {
        let class = w!("Lunetra.GuardTest");
        let instance = windows_sys::Win32::System::LibraryLoader::GetModuleHandleW(null_mut());
        RegisterClassW(&WNDCLASSW {
            lpfnWndProc: Some(DefWindowProcW),
            lpszClassName: class,
            hInstance: instance,
            ..Default::default()
        });
        let hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            class,
            class,
            WS_POPUP,
            -30000,
            -30000,
            2,
            2,
            null_mut(),
            null_mut(),
            instance,
            null_mut(),
        );
        ensure!(!hwnd.is_null() && hwnd == target(true), "fixture setup");
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        let mut helper = Guard::start(true)?;
        ensure!(helper.pulse(false) && wait_for(hwnd, false), "fixture hide");
        ensure!(helper.pulse(true) && wait_for(hwnd, true), "fixture peek");
        ensure!(
            helper.pulse(false) && wait_for(hwnd, false),
            "fixture hide again"
        );
        helper.0.stdin.take();
        ensure!(wait_for(hwnd, true), "fixture restore on EOF");
        DestroyWindow(hwnd);
    }
    Ok(())
}

#[test]
fn release_on_eof_timeout_and_tray_peek() {
    for disconnect in [true, false] {
        let (tx, rx) = mpsc::channel();
        for c in b"HSH" {
            tx.send(*c).unwrap();
        }
        if disconnect {
            drop(tx);
        }
        let mut sequence = vec![];
        supervise(rx, Duration::from_millis(2), |h| sequence.push(h));
        assert_eq!(sequence, [true, false, true, false]);
    }
}
