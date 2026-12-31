//! A ring at every press of the mouse, for showing something to others or recording it. A hook on a thread of its own
//! while it is wanted; where one pressed is not kept.

use crate::files::aside;
use crate::find_mouse::ring;
use crate::pick::{scale_at, Canvas, ACCENT};
use crate::window_ops::answer;
use core::ffi::c_void;
use std::sync::atomic::{AtomicI32, AtomicIsize, AtomicU32, Ordering};
use std::sync::{mpsc, Mutex};
use std::time::{Duration, Instant};
use windows::core::{w, PCWSTR};
use windows::Win32::Foundation::{COLORREF, HWND, LPARAM, LRESULT, POINT, SIZE, WPARAM};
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

struct ActiveRing {
    window: HWND,
    canvas: Canvas,
    place: POINT,
    size: i32,
    scale: f32,
    colour: u32,
    began: Instant,
}

static RING_TX: Mutex<Option<mpsc::Sender<(POINT, bool)>>> = Mutex::new(None);

fn run_rings(rx: mpsc::Receiver<(POINT, bool)>) {
    let mut active: Vec<ActiveRing> = Vec::new();
    let spawn_ring = |at: POINT, right: bool| -> Option<ActiveRing> {
        let scale = scale_at(at).0;
        let size = (90. * scale) as i32;
        let canvas = Canvas::new(size, size)?;
        let place = POINT { x: at.x - size / 2, y: at.y - size / 2 };
        let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let window = unsafe { CreateWindowExW(style, w!("STATIC"), PCWSTR::null(), WS_POPUP, place.x, place.y, size, size, None, None, None, None).ok()? };
        unsafe { let _ = ShowWindow(window, SW_SHOWNA); }
        WINDOW.store(window.0 as isize, Ordering::Release);
        Some(ActiveRing { window, canvas, place, size, scale, colour: if right { RIGHT } else { ACCENT }, began: Instant::now() })
    };
    loop {
        if active.is_empty() {
            let Ok((at, right)) = rx.recv() else { break };
            if let Some(one) = spawn_ring(at, right) {
                active.push(one);
            } else {
                RINGS.fetch_sub(1, Ordering::AcqRel);
            }
        }
        while let Ok((at, right)) = rx.try_recv() {
            if let Some(one) = spawn_ring(at, right) {
                active.push(one);
            } else {
                RINGS.fetch_sub(1, Ordering::AcqRel);
            }
        }
        let mut i = 0;
        while i < active.len() {
            let t = active[i].began.elapsed().as_millis() as f32 / 420.;
            if t >= 1. {
                let done = active.swap_remove(i);
                let _ = WINDOW.compare_exchange(done.window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
                unsafe { let _ = DestroyWindow(done.window); }
                RINGS.fetch_sub(1, Ordering::AcqRel);
                continue;
            }
            let out = 1. - (1. - t).powi(3);
            let scale = active[i].scale;
            let colour = active[i].colour;
            let size = active[i].size;
            let place = active[i].place;
            let window = active[i].window;
            ring(&mut active[i].canvas, (10. + 22. * out) * scale, 3.5 * scale, 1. - t * t, colour);
            let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, SourceConstantAlpha: 255, AlphaFormat: AC_SRC_ALPHA as u8, ..Default::default() };
            unsafe {
                let _ = UpdateLayeredWindow(window, None, Some(&place), Some(&SIZE { cx: size, cy: size }), Some(active[i].canvas.dc), Some(&POINT::default()), COLORREF(0), Some(&blend), ULW_ALPHA);
            }
            i += 1;
        }
        if !active.is_empty() {
            answer();
            std::thread::sleep(Duration::from_millis(12));
        }
    }
    for done in active {
        let _ = WINDOW.compare_exchange(done.window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
        unsafe { let _ = DestroyWindow(done.window); }
        RINGS.fetch_sub(1, Ordering::AcqRel);
    }
}

fn mark(at: POINT, right: bool) {
    if RINGS.fetch_add(1, Ordering::AcqRel) >= MOST {
        RINGS.fetch_sub(1, Ordering::AcqRel);
        return;
    }
    let mut slot = RING_TX.lock().unwrap_or_else(|e| e.into_inner());
    let sent = slot.as_ref().is_some_and(|tx| tx.send((at, right)).is_ok());
    if !sent {
        let (tx, rx) = mpsc::channel();
        let _ = tx.send((at, right));
        if aside("press rings worker", move || run_rings(rx)) {
            *slot = Some(tx);
        } else {
            *slot = None;
            RINGS.fetch_sub(1, Ordering::AcqRel);
        }
    }
}

fn listen(turn: u32) {
    unsafe {
        // Makes the thread's queue, so that the word to end reaches it.
        let mut message = MSG::default();
        let _ = PeekMessageW(&mut message, None, WM_USER, WM_USER, PM_NOREMOVE);
        THREAD.store(GetCurrentThreadId(), Ordering::SeqCst);
        if TURN.load(Ordering::SeqCst) != turn {
            let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
            return;
        }
        let hook = GetModuleHandleW(None).ok().and_then(|module| SetWindowsHookExW(WH_MOUSE_LL, Some(pressed), Some(module.into()), 0).ok());
        while TURN.load(Ordering::SeqCst) == turn && GetMessageW(&mut message, None, 0, 0).0 > 0 {}
        if let Some(hook) = hook {
            let _ = UnhookWindowsHookEx(hook);
        }
        let _ = THREAD.compare_exchange(GetCurrentThreadId(), 0, Ordering::SeqCst, Ordering::Relaxed);
    }
}

#[no_mangle]
pub extern "C" fn otb_clicks_set(wanted: bool) {
    static ON: AtomicU32 = AtomicU32::new(0);
    if ON.swap(wanted.into(), Ordering::AcqRel) == u32::from(wanted) {
        return;
    }
    let turn = TURN.fetch_add(1, Ordering::SeqCst) + 1;
    let thread = THREAD.load(Ordering::SeqCst);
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
