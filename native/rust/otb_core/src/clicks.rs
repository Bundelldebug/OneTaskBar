//! A ring at every press of the mouse, for showing something to others or recording it. A hook on a thread of its own
//! while it is wanted; where one pressed is not kept.

use crate::files::aside;
use crate::find_mouse::ring;
use crate::pick::{scale_at, Canvas, ACCENT};
use crate::window_ops::answer;
use core::ffi::c_void;
use std::sync::atomic::{AtomicI32, AtomicIsize, AtomicU32, Ordering};
use std::time::{Duration, Instant};
use windows::core::{w, PCWSTR};
use windows::Win32::Foundation::{COLORREF, LPARAM, LRESULT, POINT, SIZE, WPARAM};
use windows::Win32::Graphics::Gdi::{AC_SRC_ALPHA, AC_SRC_OVER, BLENDFUNCTION};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::Threading::GetCurrentThreadId;
use windows::Win32::UI::WindowsAndMessaging::*;

/// Rings at once: faster presses go without.
const MOST: i32 = 6;
const RIGHT: u32 = 0xF2994A;
static THREAD: AtomicU32 = AtomicU32::new(0);
static TURN: AtomicU32 = AtomicU32::new(0);
static RINGS: AtomicI32 = AtomicI32::new(0);
static WINDOW: AtomicIsize = AtomicIsize::new(0);

unsafe extern "system" fn pressed(code: i32, w: WPARAM, l: LPARAM) -> LRESULT {
    if code >= 0 && [WM_LBUTTONDOWN, WM_RBUTTONDOWN].contains(&(w.0 as u32)) {
        if let Some(facts) = (l.0 as *const MSLLHOOKSTRUCT).as_ref() {
            mark(facts.pt, w.0 as u32 == WM_RBUTTONDOWN);
        }
    }
    CallNextHookEx(None, code, w, l)
}

fn mark(at: POINT, right: bool) {
    if RINGS.fetch_add(1, Ordering::AcqRel) >= MOST {
        RINGS.fetch_sub(1, Ordering::AcqRel);
        return;
    }
    let started = aside("press ring", move || {
        show(at, if right { RIGHT } else { ACCENT });
        RINGS.fetch_sub(1, Ordering::AcqRel);
    });
    if !started {
        RINGS.fetch_sub(1, Ordering::AcqRel);
    }
}

fn show(at: POINT, colour: u32) {
    let scale = scale_at(at).0;
    let size = (90. * scale) as i32;
    let Some(mut canvas) = Canvas::new(size, size) else { return };
    unsafe {
        let place = POINT { x: at.x - size / 2, y: at.y - size / 2 };
        let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let Ok(window) = CreateWindowExW(style, w!("STATIC"), PCWSTR::null(), WS_POPUP, place.x, place.y, size, size, None, None, None, None) else { return };
        let _ = ShowWindow(window, SW_SHOWNA);
        WINDOW.store(window.0 as isize, Ordering::Release);
        let began = Instant::now();
        loop {
            let t = began.elapsed().as_millis() as f32 / 420.;
            if t >= 1. {
                break;
            }
            let out = 1. - (1. - t).powi(3);
            ring(&mut canvas, (10. + 22. * out) * scale, 3.5 * scale, 1. - t * t, colour);
            let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, SourceConstantAlpha: 255, AlphaFormat: AC_SRC_ALPHA as u8, ..Default::default() };
            let _ = UpdateLayeredWindow(window, None, Some(&place), Some(&SIZE { cx: size, cy: size }), Some(canvas.dc), Some(&POINT::default()), COLORREF(0), Some(&blend), ULW_ALPHA);
            answer();
            std::thread::sleep(Duration::from_millis(12));
        }
        let _ = WINDOW.compare_exchange(window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
        let _ = DestroyWindow(window);
    }
}

fn listen(turn: u32) {
    unsafe {
        // Makes the thread's queue, so that the word to end reaches it.
        let mut message = MSG::default();
        let _ = PeekMessageW(&mut message, None, WM_USER, WM_USER, PM_NOREMOVE);
        THREAD.store(GetCurrentThreadId(), Ordering::Release);
        let hook = GetModuleHandleW(None).ok().and_then(|module| SetWindowsHookExW(WH_MOUSE_LL, Some(pressed), Some(module.into()), 0).ok());
        while TURN.load(Ordering::Acquire) == turn && GetMessageW(&mut message, None, 0, 0).0 > 0 {}
        if let Some(hook) = hook {
            let _ = UnhookWindowsHookEx(hook);
        }
        let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::AcqRel, Ordering::Relaxed);
    }
}

#[no_mangle]
pub extern "C" fn otb_clicks_set(wanted: bool) {
    static ON: AtomicU32 = AtomicU32::new(0);
    if ON.swap(wanted.into(), Ordering::AcqRel) == u32::from(wanted) {
        return;
    }
    let turn = TURN.fetch_add(1, Ordering::AcqRel) + 1;
    let thread = THREAD.load(Ordering::Acquire);
    if thread != 0 {
        let _ = unsafe { PostThreadMessageW(thread, WM_QUIT, WPARAM(0), LPARAM(0)) };
    }
    if wanted {
        aside("press rings", move || listen(turn));
    }
}

/// For the checks: a ring without a press.
#[no_mangle]
pub extern "C" fn otb_clicks_probe(x: i32, y: i32, right: bool) {
    mark(POINT { x, y }, right);
}

#[no_mangle]
pub extern "C" fn otb_clicks_window() -> *mut c_void {
    WINDOW.load(Ordering::Acquire) as *mut c_void
}
