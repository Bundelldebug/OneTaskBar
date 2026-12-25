//! Ctrl pressed twice shows where the pointer is: a ring closes in on it.

use crate::files::aside;
use crate::pick::{scale_at, Canvas, ACCENT};
use crate::window_ops::answer;
use core::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicIsize, Ordering};
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::core::{w, PCWSTR};
use windows::Win32::Foundation::{COLORREF, POINT, SIZE};
use windows::Win32::Graphics::Gdi::{AC_SRC_ALPHA, AC_SRC_OVER, BLENDFUNCTION};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DestroyWindow, GetCursorPos, ShowWindow, UpdateLayeredWindow, SW_SHOWNA, ULW_ALPHA, WS_EX_LAYERED, WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW, WS_EX_TOPMOST, WS_EX_TRANSPARENT, WS_POPUP,
};

/// Between the first press and the second release.
const TWICE: u64 = 500;
const LEFT_CTRL: u32 = 0xA2;
const RIGHT_CTRL: u32 = 0xA3;

/// Two short presses of the same Ctrl key with no other key among them.
#[derive(Default)]
struct Taps {
    key: u32,
    first: u64,
    down: bool,
    done: u32,
}

impl Taps {
    fn key(&mut self, key: u32, down: bool, now: u64) -> bool {
        if key != LEFT_CTRL && key != RIGHT_CTRL {
            *self = Taps::default();
            return false;
        }
        if down {
            // Held down it repeats: that is no second press.
            if !self.down && (key != self.key || self.done != 1 || now.saturating_sub(self.first) > TWICE) {
                *self = Taps { key, first: now, ..Taps::default() };
            }
            self.down = true;
            return false;
        }
        let ended = self.down && key == self.key && now.saturating_sub(self.first) <= TWICE;
        self.down = false;
        self.done = if ended { self.done + 1 } else { 0 };
        let twice = self.done == 2;
        if twice {
            *self = Taps::default();
        }
        twice
    }
}

static TAPS: Mutex<Taps> = Mutex::new(Taps { key: 0, first: 0, down: false, done: 0 });
static SHOWING: AtomicBool = AtomicBool::new(false);
static WINDOW: AtomicIsize = AtomicIsize::new(0);

/// A ring of `radius` about the middle of the picture, softer to the outside.
pub fn ring(canvas: &mut Canvas, radius: f32, thick: f32, much: f32, colour: u32) {
    let (width, middle) = (canvas.width, canvas.width as f32 / 2.);
    for (i, pixel) in canvas.pixels_mut().iter_mut().enumerate() {
        let (x, y) = ((i as i32 % width) as f32 + 0.5 - middle, (i as i32 / width) as f32 + 0.5 - middle);
        let far = (x.hypot(y) - radius).abs();
        let line = (thick / 2. + 0.5 - far).clamp(0., 1.);
        let glow = 0.35 * (1. - far / (thick * 4.)).clamp(0., 1.).powi(2);
        let alpha = line.max(glow) * much;
        let part = |shift: u32| (((colour >> shift & 255) as f32 * alpha + 0.5) as u32) << shift;
        *pixel = ((alpha * 255. + 0.5) as u32) << 24 | part(16) | part(8) | part(0);
    }
}

fn show(moves: bool) {
    let mut at = POINT::default();
    if unsafe { GetCursorPos(&mut at) }.is_err() {
        return;
    }
    let scale = scale_at(at).0;
    let size = (260. * scale) as i32;
    let Some(mut canvas) = Canvas::new(size, size) else { return };
    unsafe {
        let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let Ok(window) = CreateWindowExW(style, w!("STATIC"), PCWSTR::null(), WS_POPUP, at.x - size / 2, at.y - size / 2, size, size, None, None, None, None) else { return };
        let _ = ShowWindow(window, SW_SHOWNA);
        WINDOW.store(window.0 as isize, Ordering::Release);
        let (began, whole) = (Instant::now(), 900.);
        loop {
            let t = began.elapsed().as_millis() as f32 / whole;
            if t >= 1. {
                break;
            }
            // Closes in for the first half, then stays round the pointer and fades.
            let near = if moves { (t * 2.).min(1.) } else { 1. };
            let radius = (24. + 96. * (1. - near).powi(3)) * scale;
            ring(&mut canvas, radius, 4. * scale, (t * 10.).min(1.) * ((1. - t) * 4.).min(1.), ACCENT);
            let _ = GetCursorPos(&mut at);
            let place = POINT { x: at.x - size / 2, y: at.y - size / 2 };
            let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, SourceConstantAlpha: 255, AlphaFormat: AC_SRC_ALPHA as u8, ..Default::default() };
            let _ = UpdateLayeredWindow(window, None, Some(&place), Some(&SIZE { cx: size, cy: size }), Some(canvas.dc), Some(&POINT::default()), COLORREF(0), Some(&blend), ULW_ALPHA);
            answer();
            std::thread::sleep(Duration::from_millis(12));
        }
        WINDOW.store(0, Ordering::Release);
        let _ = DestroyWindow(window);
    }
}

/// Shows the ring; `moves`: the animations are on. One at a time.
#[no_mangle]
pub extern "C" fn otb_find_mouse(moves: bool) {
    if SHOWING.swap(true, Ordering::AcqRel) {
        return;
    }
    let started = aside("find the pointer", move || {
        show(moves);
        SHOWING.store(false, Ordering::Release);
    });
    if !started {
        SHOWING.store(false, Ordering::Release);
    }
}

/// Every key the hook sees; true when Ctrl was just pressed twice.
#[no_mangle]
pub extern "C" fn otb_find_mouse_key(key: u32, down: bool, now: u64) -> bool {
    TAPS.lock().is_ok_and(|mut taps| taps.key(key, down, now))
}

/// For the checks.
#[no_mangle]
pub extern "C" fn otb_find_mouse_window() -> *mut c_void {
    WINDOW.load(Ordering::Acquire) as *mut c_void
}

#[cfg(test)]
mod tests {
    use super::*;

    fn play(keys: &[(u32, bool, u64)]) -> usize {
        let mut taps = Taps::default();
        keys.iter().filter(|(key, down, now)| taps.key(*key, *down, *now)).count()
    }

    #[test]
    fn twice_and_nothing_else() {
        let c = LEFT_CTRL;
        assert_eq!(play(&[(c, true, 0), (c, false, 80), (c, true, 200), (c, false, 280)]), 1);
        assert_eq!(play(&[(c, true, 0), (c, false, 80), (c, true, 700), (c, false, 780)]), 0);
        assert_eq!(play(&[(c, true, 0), (c, true, 30), (c, true, 60), (c, false, 90)]), 0);
        assert_eq!(play(&[(c, true, 0), (0x43, true, 40), (0x43, false, 60), (c, false, 80), (c, true, 150), (c, false, 200)]), 0);
        assert_eq!(play(&[(c, true, 0), (c, false, 50), (RIGHT_CTRL, true, 100), (RIGHT_CTRL, false, 150)]), 0);
        // A slow first press does not spoil the next two.
        assert_eq!(play(&[(c, true, 0), (c, false, 900), (c, true, 1000), (c, false, 1050), (c, true, 1100), (c, false, 1150)]), 1);
    }

    #[test]
    fn the_middle_stays_clear() {
        let mut canvas = Canvas::new(200, 200).unwrap();
        ring(&mut canvas, 60., 4., 1., ACCENT);
        let pixels = canvas.pixels_mut();
        assert_eq!((pixels[100 * 200 + 100], pixels[100 * 200 + 160] >> 24, pixels[0]), (0, 255, 0));
    }
}
