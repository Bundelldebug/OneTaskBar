//! A piece of the screen kept above the other windows: dragged about, larger or smaller with the wheel, paler with
//! Ctrl and the wheel, gone with a right click, a double click or Esc.

use crate::ffi::string;
use crate::ink::Ink;
use windows::Win32::UI::WindowsAndMessaging::{WM_KILLFOCUS, KillTimer, WM_NCMBUTTONDOWN, WM_MBUTTONDOWN};
use windows::Win32::UI::Input::KeyboardAndMouse::{GetKeyState, ReleaseCapture, SetCapture, VK_SHIFT, VK_CONTROL};
use windows::Win32::UI::WindowsAndMessaging::{HTCLIENT, WM_LBUTTONDOWN, WM_CAPTURECHANGED, WM_NCMBUTTONUP, WM_MBUTTONUP};
use crate::files::aside;
use crate::notes::{self, Note};
use crate::pick::{beyond, inside, mix, paper, scale_at, Canvas};
use crate::layouts::program_of;
use crate::window_ops::back_on_screen;
use core::ffi::c_void;
use std::cell::RefCell;
use std::sync::atomic::{AtomicI32, AtomicIsize, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};
use windows::core::w;
use windows::Win32::Foundation::{COLORREF, HWND, LPARAM, LRESULT, POINT, RECT, SIZE, WPARAM};
use windows::Win32::Graphics::Gdi::{AC_SRC_ALPHA, AC_SRC_OVER, BLENDFUNCTION};
use windows::Win32::System::DataExchange::GetClipboardOwner;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::Input::KeyboardAndMouse::VK_ESCAPE;
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, DestroyWindow, DispatchMessageW, GetCursorPos, GetMessageW, GetWindowLongPtrW, GetWindowRect, LoadCursorW, PostMessageW, PostQuitMessage, RegisterClassW, SetTimer, SetWindowLongPtrW, ShowWindow,
    TranslateMessage, UpdateLayeredWindow, GWLP_USERDATA, HTCAPTION, IDC_HAND, IDC_SIZEALL, MSG, SW_SHOWNA, ULW_ALPHA, WM_CLOSE, WM_DISPLAYCHANGE, WM_EXITSIZEMOVE, WM_KEYDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_MOUSEWHEEL, WM_RBUTTONUP, WM_TIMER, WM_NCHITTEST, WM_NCLBUTTONDBLCLK, WM_NCRBUTTONUP,
    WNDCLASSW, WS_EX_LAYERED, WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW, WS_EX_TOPMOST, WS_POPUP,
};

/// Each keeps a thread and its picture.
const MOST: i32 = 12;
static KEPT: AtomicI32 = AtomicI32::new(0);
static LAST: AtomicIsize = AtomicIsize::new(0);
static SHOT: AtomicIsize = AtomicIsize::new(0);

fn pointer() -> Option<POINT> {
    let mut p = POINT::default();
    unsafe { GetCursorPos(&mut p) }.ok()?;
    Some(p)
}

fn pulled(start: POINT, scale: f32) -> bool {
    pointer().is_some_and(|p| (p.x - start.x).abs().max((p.y - start.y).abs()) as f32 >= 6. * scale)
}

struct Pin {
    middle: Option<POINT>,
    ink: Ink,
    drag_base: Option<(i32, i32, Vec<u32>)>,
    piece: Vec<u32>,
    width: i32,
    height: i32,
    scale: f32, // of the screen, for the corners
    size: f32,
    alpha: f32,
    rest: i32, // of a wheel's small steps
    note: Option<Note>, // kept in the file, as a note is
}

impl Pin {
    fn shown(&self) -> (i32, i32) {
        ((self.width as f32 * self.size).round().max(1.) as i32, (self.height as f32 * self.size).round().max(1.) as i32)
    }

    /// The picture at its size with round corners and a thin edge.
    fn draw(&mut self) -> Option<Canvas> {
        let (width, height) = self.shown();
        let mut canvas = Canvas::new(width, height)?;
        // Cache the resampled background only during an active drag.
        if let Some((w, h, base)) = &self.drag_base {
            if (*w, *h) == (width, height) {
                canvas.pixels_mut().copy_from_slice(base);
                self.ink.paint(canvas.pixels_mut(), width, height, self.size);
                return Some(canvas);
            }
        }
        let whole = RECT { left: 0, top: 0, right: width, bottom: height };
        let radius = (10. * self.scale).min(width.min(height) as f32 / 4.);
        let at = |x: i32, y: i32| self.piece[(y.clamp(0, self.height - 1) * self.width + x.clamp(0, self.width - 1)) as usize];
        let same = self.size == 1.;
        for y in 0..height {
            for x in 0..width {
                let colour = if same {
                    at(x, y)
                } else {
                    let (fx, fy) = (((x as f32 + 0.5) / self.size - 0.5).max(0.), ((y as f32 + 0.5) / self.size - 0.5).max(0.));
                    let (x0, y0) = (fx as i32, fy as i32);
                    mix(mix(at(x0, y0), at(x0 + 1, y0), fx.fract()), mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx.fract()), fy.fract())
                };
                let far = beyond(x as f32 + 0.5, y as f32 + 0.5, whole, radius);
                let much = inside(far);
                let edged = mix(colour, 0xFFFFFF, 0.55 * inside(-far - 1.5));
                canvas.pixels_mut()[(y * width + x) as usize] = mix(0, edged, much) | ((much * 255. + 0.5) as u32) << 24;
            }
        }
        if self.ink.drawing() {
            self.drag_base = Some((width, height, canvas.pixels_mut().to_vec()));
        }
        self.ink.paint(canvas.pixels_mut(), width, height, self.size);
        Some(canvas)
    }

    fn show(&mut self, window: HWND, at: POINT) {
        let Some(canvas) = self.draw() else { return };
        let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, SourceConstantAlpha: (self.alpha * 255.) as u8, AlphaFormat: AC_SRC_ALPHA as u8, ..Default::default() };
        let size = SIZE { cx: canvas.width, cy: canvas.height };
        let _ = unsafe { UpdateLayeredWindow(window, None, Some(&at), Some(&size), Some(canvas.dc), Some(&POINT::default()), COLORREF(0), Some(&blend), ULW_ALPHA) };
    }

    fn redraw(&mut self, window: HWND) {
        let mut rect = RECT::default();
        if unsafe { GetWindowRect(window, &mut rect) }.is_ok() {
            self.show(window, POINT { x: rect.left, y: rect.top });
        }
    }

    fn adjust(&mut self, window: HWND, action: crate::pin_keys::Action) {
        use crate::pin_keys::{position, Action};
        use windows::Win32::UI::WindowsAndMessaging::{SetWindowPos, SWP_NOACTIVATE, SWP_NOSIZE, SWP_NOZORDER};

        if let Action::Opacity(step) = action {
            let next = (self.alpha + step as f32 * 0.1).clamp(0.2, 1.);
            if next != self.alpha {
                self.alpha = next;
                self.redraw(window);
            }
            return;
        }
        let mut rect = RECT::default();
        if unsafe { GetWindowRect(window, &mut rect) }.is_err() {
            return;
        }
        let center = POINT { x: rect.left + (rect.right - rect.left) / 2, y: rect.top + (rect.bottom - rect.top) / 2 };
        if let Action::Zoom(step) = action {
            let previous = self.size;
            self.resized(step);
            if self.size != previous {
                let (width, height) = self.shown();
                self.show(window, POINT { x: center.x - width / 2, y: center.y - height / 2 });
            }
            return;
        }
        let (_, work) = scale_at(center);
        if work.right <= work.left || work.bottom <= work.top {
            return;
        }
        let delta = match action {
            Action::Move(x, y) => Some((x, y)),
            _ => None,
        };
        let (x, y) = position(rect, work, delta);
        if x != rect.left || y != rect.top {
            let _ = unsafe { SetWindowPos(window, None, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) };
        }
    }

    fn view_key(&mut self, window: HWND, key: usize) {
        if key == 0x30 {
            if self.alpha != 1. {
                self.alpha = 1.;
                self.redraw(window);
            }
            return;
        }
        let mut rect = RECT::default();
        if unsafe { GetWindowRect(window, &mut rect) }.is_err() {
            return;
        }
        let center = POINT { x: rect.left + (rect.right - rect.left) / 2, y: rect.top + (rect.bottom - rect.top) / 2 };
        let (scale, work) = scale_at(center);
        let (w, h) = (work.right - work.left, work.bottom - work.top);
        if w <= 0 || h <= 0 {
            return;
        }
        use crate::pin_transform::Transform;
        let transform = match key {
            0x52 => Some(Transform::Right),
            0x4c => Some(Transform::Left),
            0x48 => Some(Transform::Horizontal),
            0x56 => Some(Transform::Vertical),
            0x32 => Some(Transform::Half),
            _ => None,
        };
        if let Some(op) = transform {
            self.drag_base = None;
            self.ink.transform(op, self.width, self.height);
            (self.width, self.height) = op.pixels(&mut self.piece, self.width, self.height);
        }
        self.scale = scale;
        self.size = if transform.is_some() {
            self.size
        } else if key == 0x31 {
            1.
        } else {
            (w as f32 / self.width as f32).min(h as f32 / self.height as f32).min(1.)
        };
        let (width, height) = self.shown();
        let x = (center.x - width / 2).clamp(work.left, (work.right - width).max(work.left));
        let y = (center.y - height / 2).clamp(work.top, (work.bottom - height).max(work.top));
        self.show(window, POINT { x, y });
    }

    fn point(&self, l: LPARAM) -> (i32, i32) {
        let coord = |v: i16, bound: i32| ((v as f32 / self.size).round() as i32).clamp(0, bound - 1);
        (coord(l.0 as i16, self.width), coord((l.0 >> 16) as i16, self.height))
    }

    /// Where and how a note is now.
    fn remember(&mut self, window: HWND) {
        let (size, alpha) = (self.size, self.alpha);
        if let Some(note) = &mut self.note {
            let mut at = RECT::default();
            if unsafe { GetWindowRect(window, &mut at) }.is_ok() {
                (note.x, note.y, note.size, note.alpha) = (at.left, at.top, size, alpha);
                notes::put(note.clone());
            }
        }
    }

    /// The user is done with it.
    fn leave(&mut self) {
        if let Some(note) = self.note.take() {
            notes::remove(note.id);
        }
        unsafe { PostQuitMessage(0) };
    }

    /// About its middle, never too small to take hold of or larger than is of use.
    fn resized(&mut self, steps: i32) {
        let least = (48. / self.width.min(self.height) as f32).clamp(0.05, 1.);
        let most = (3000. / self.width.max(self.height) as f32).clamp(1., 6.);
        self.size = (self.size * 1.1f32.powi(steps)).clamp(least, most);
        if (self.size - 1.).abs() < 0.04 {
            self.size = 1.;
        }
    }
}

unsafe extern "system" fn procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    let Some(cell) = (GetWindowLongPtrW(window, GWLP_USERDATA) as *const RefCell<Pin>).as_ref() else { return DefWindowProcW(window, message, w, l) };
    // Never hold a RefMut across Win32 calls that can synchronously re-enter this procedure (SetCapture, ReleaseCapture, DoDragDrop, DefWindowProcW).
    match message {
        // Keep the normal caption drag and leave text notes alone.
        WM_NCHITTEST => {
            let hit_client = cell.try_borrow().ok().is_some_and(|pin| {
                pin.note.is_none() && (pin.ink.armed() || pin.ink.drawing()
                    || GetKeyState(VK_SHIFT.0.into()) < 0 || GetKeyState(VK_CONTROL.0.into()) < 0)
            });
            return LRESULT((if hit_client { HTCLIENT } else { HTCAPTION }) as isize);
        }
        WM_LBUTTONDOWN => {
            let began = cell.try_borrow_mut().ok().is_some_and(|mut pin| {
                if pin.note.is_some() { return false; }
                let pt = pin.point(l);
                pin.ink.begin(w.0, pt)
            });
            if began {
                SetCapture(window);
                if let Ok(mut pin) = cell.try_borrow_mut() { pin.redraw(window); }
            }
        }
        WM_MOUSEMOVE | WM_LBUTTONUP => {
            let mut handled_ink = false;
            let mut release_after = false;
            let mut drag_dib: Option<Vec<u32>> = None;
            if let Ok(mut pin) = cell.try_borrow_mut() {
                if pin.ink.drawing() {
                    let pt = pin.point(l);
                    pin.ink.extend(pt);
                    if message == WM_LBUTTONUP {
                        pin.ink.finish();
                        pin.drag_base = None;
                        release_after = true;
                    }
                    pin.redraw(window);
                    handled_ink = true;
                } else if message == WM_MOUSEMOVE && pin.middle.is_some_and(|at| pulled(at, pin.scale)) {
                    pin.middle = None;
                    drag_dib = Some(crate::clip::marked_bitmap(&pin.piece, pin.width, pin.height, &pin.ink));
                }
            }
            if release_after {
                let _ = ReleaseCapture();
            } else if let Some(dib) = drag_dib {
                let _ = ReleaseCapture();
                crate::outbound::image(&dib, true);
            } else if !handled_ink {
                return DefWindowProcW(window, message, w, l);
            }
        }
        WM_NCMBUTTONDOWN | WM_MBUTTONDOWN => {
            let capture = cell.try_borrow_mut().ok().is_some_and(|mut pin| {
                if pin.note.is_some() || pin.ink.drawing() { return false; }
                pin.middle = pointer();
                true
            });
            if capture {
                SetCapture(window);
            }
        }
        WM_CAPTURECHANGED => {
            if let Ok(mut pin) = cell.try_borrow_mut() {
                pin.middle = None;
                pin.ink.finish();
                pin.drag_base = None;
            }
        }
        WM_RBUTTONUP => {
            enum Act { Default, None, ReleaseUndo, Leave }
            let act = cell.try_borrow_mut().ok().map_or(Act::Default, |mut pin| {
                if pin.note.is_none() && w.0 & 12 == 12 && !pin.ink.drawing() {
                    if pin.ink.redo() { pin.redraw(window); }
                    Act::None
                } else if pin.note.is_none() && w.0 & 4 != 0 {
                    let drawing = pin.ink.drawing();
                    if pin.ink.undo() { pin.redraw(window); }
                    if drawing {
                        pin.drag_base = None;
                        Act::ReleaseUndo
                    } else {
                        Act::None
                    }
                } else {
                    Act::Leave
                }
            });
            match act {
                Act::ReleaseUndo => { let _ = ReleaseCapture(); }
                Act::Leave => { if let Ok(mut pin) = cell.try_borrow_mut() { pin.leave(); } }
                Act::Default => return DefWindowProcW(window, message, w, l),
                Act::None => {}
            }
        }
        WM_KILLFOCUS => {
            if let Ok(mut pin) = cell.try_borrow_mut() {
                pin.ink.cancel_tool();
            }
            return DefWindowProcW(window, message, w, l);
        }
        WM_KEYDOWN => {
            enum KeyAct { Default, None, Leave }
            let act = cell.try_borrow_mut().ok().map_or(KeyAct::Default, |mut pin| {
                if pin.note.is_some() || pin.ink.drawing() || pin.middle.is_some() {
                    return KeyAct::Default;
                }
                if let Some(action) = crate::pin_keys::action(w.0, GetKeyState(VK_SHIFT.0.into()) < 0) {
                    pin.adjust(window, action);
                    return KeyAct::None;
                }
                if l.0 & (1 << 30) != 0 {
                    return KeyAct::None;
                }
                match w.0 {
                    key if pin.ink.arm(key) => KeyAct::None,
                    _ if w.0 as u16 == VK_ESCAPE.0 && pin.ink.cancel_tool() => KeyAct::None,
                    0x5a if pin.ink.undo() => { pin.redraw(window); KeyAct::None }
                    0x59 if pin.ink.redo() => { pin.redraw(window); KeyAct::None }
                    0x30 | 0x31 | 0x46 | 0x52 | 0x4c | 0x48 | 0x56 | 0x32 => { pin.view_key(window, w.0); KeyAct::None }
                    _ if w.0 as u16 == VK_ESCAPE.0 => KeyAct::Leave,
                    _ => KeyAct::Default,
                }
            });
            match act {
                KeyAct::Leave => { if let Ok(mut pin) = cell.try_borrow_mut() { pin.leave(); } }
                KeyAct::Default => return DefWindowProcW(window, message, w, l),
                KeyAct::None => {}
            }
        }
        WM_NCMBUTTONUP | WM_MBUTTONUP => {
            let bytes = cell.try_borrow_mut().ok().and_then(|mut pin| {
                pin.middle.take()?;
                Some(crate::clip::marked_bitmap(&pin.piece, pin.width, pin.height, &pin.ink))
            });
            if let Some(bytes) = bytes {
                let _ = ReleaseCapture();
                crate::clip::copy_bitmap(window, &bytes);
            } else {
                return DefWindowProcW(window, message, w, l);
            }
        }
        WM_MOUSEWHEEL => {
            let mut at = RECT::default();
            let _ = GetWindowRect(window, &mut at);
            if let Ok(mut pin) = cell.try_borrow_mut() {
                let steps = crate::window_ops::otb_wheel_notches(&mut pin.rest, i32::from((w.0 >> 16) as u16 as i16));
                if steps == 0 {
                    return LRESULT(0);
                }
                if w.0 & 0x8 != 0 {
                    pin.alpha = (pin.alpha + steps as f32 * 0.1).clamp(0.2, 1.);
                } else {
                    pin.resized(steps);
                }
                let (width, height) = pin.shown();
                pin.show(window, POINT { x: (at.left + at.right - width) / 2, y: (at.top + at.bottom - height) / 2 });
                pin.remember(window);
            }
        }
        WM_EXITSIZEMOVE => { if let Ok(mut pin) = cell.try_borrow_mut() { pin.remember(window); } }
        WM_DISPLAYCHANGE => back_on_screen(window),
        WM_NCRBUTTONUP | WM_NCLBUTTONDBLCLK | WM_CLOSE => { if let Ok(mut pin) = cell.try_borrow_mut() { pin.leave(); } }
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

fn live(pin: Box<Pin>, at: POINT) {
    unsafe {
        let Ok(instance) = GetModuleHandleW(None) else { return };
        let class = WNDCLASSW { lpfnWndProc: Some(procedure), hInstance: instance.into(), hCursor: LoadCursorW(None, IDC_SIZEALL).unwrap_or_default(), lpszClassName: w!("OneTaskBar.Native.Pin"), ..Default::default() };
        RegisterClassW(&class);
        let style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
        let Ok(window) = CreateWindowExW(style, class.lpszClassName, w!("One TaskBar"), WS_POPUP, at.x, at.y, pin.width, pin.height, None, None, Some(instance.into()), None) else { return };
        let cell = Box::new(RefCell::new(*pin));
        SetWindowLongPtrW(window, GWLP_USERDATA, &*cell as *const RefCell<Pin> as isize);
        cell.borrow_mut().show(window, at);
        let _ = ShowWindow(window, SW_SHOWNA);
        LAST.store(window.0 as isize, Ordering::Release);
        let mut message = MSG::default();
        while GetMessageW(&mut message, None, 0, 0).0 > 0 {
            let _ = TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        let _ = LAST.compare_exchange(window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        let _ = DestroyWindow(window);
    }
}

/// Shows `piece` where it was taken from. False when there are too many already.
pub fn keep(piece: Vec<u32>, width: i32, height: i32, at: POINT, scale: f32, note: Option<Note>) -> bool {
    let size = note.as_ref().map_or(1., |note| note.size);
    keep_sized(piece, width, height, at, scale, note, size)
}

pub(crate) fn keep_sized(piece: Vec<u32>, width: i32, height: i32, at: POINT, scale: f32, note: Option<Note>, size: f32) -> bool {
    if KEPT.fetch_add(1, Ordering::AcqRel) >= MOST {
        KEPT.fetch_sub(1, Ordering::AcqRel);
        return false;
    }
    let pin = Box::new(Pin { middle: None, drag_base: None, ink: Ink::default(), piece, width, height, scale, size, alpha: note.as_ref().map_or(1., |note| note.alpha), rest: 0, note });
    let started = aside("screen pin", move || {
        live(pin, POINT { x: at.x, y: at.y });
        KEPT.fetch_sub(1, Ordering::AcqRel);
    });
    if !started {
        KEPT.fetch_sub(1, Ordering::AcqRel);
    }
    started
}

// ---- a screenshot that has just been taken ----

const STAYS: u32 = 6000;

/// The small picture waiting in the corner, and the whole one.
struct Shot {
    press: Option<POINT>,
    small: Pin,
    whole: Option<(Vec<u32>, i32, i32)>,
}

unsafe extern "system" fn shot_procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    let Some(cell) = (GetWindowLongPtrW(window, GWLP_USERDATA) as *const RefCell<Shot>).as_ref() else { return DefWindowProcW(window, message, w, l) };
    match message {
        WM_LBUTTONDOWN => {
            if let Ok(mut shot) = cell.try_borrow_mut() {
                shot.press = pointer();
            }
            let _ = KillTimer(Some(window), 1);
            SetCapture(window);
        }
        WM_CAPTURECHANGED => {
            let had_press = cell.try_borrow_mut().ok().is_some_and(|mut shot| shot.press.take().is_some());
            if had_press {
                SetTimer(Some(window), 1, STAYS, None);
            }
        }
        WM_MOUSEMOVE => {
            let dib = cell.try_borrow_mut().ok().and_then(|mut shot| {
                if shot.press.is_some_and(|at| pulled(at, shot.small.scale)) {
                    shot.press = None;
                    let (pixels, width, height) = shot.whole.as_ref()?;
                    Some(crate::clip::marked_bitmap(pixels, *width, *height, &Ink::default()))
                } else {
                    None
                }
            });
            if let Some(dib) = dib {
                let _ = ReleaseCapture();
                if crate::outbound::image(&dib, false) {
                    PostQuitMessage(0);
                } else {
                    SetTimer(Some(window), 1, STAYS, None);
                }
            } else {
                // Looked at, it stays.
                let _ = SetTimer(Some(window), 1, STAYS, None);
            }
        }
        WM_LBUTTONUP => {
            let (whole, had_press) = cell.try_borrow_mut().ok().map_or((None, false), |mut shot| {
                (shot.whole.take(), shot.press.take().is_some())
            });
            if had_press {
                let _ = ReleaseCapture();
            }
            if let Some((piece, width, height)) = whole {
                // In the middle of its screen, no larger than fits there.
                let mut at = RECT::default();
                let _ = GetWindowRect(window, &mut at);
                let (scale, work) = scale_at(POINT { x: at.left, y: at.top });
                let (wide, high) = ((work.right - work.left) as f32 * 0.8, (work.bottom - work.top) as f32 * 0.8);
                let size = (wide / width as f32).min(high / height as f32).min(1.);
                let middle = POINT { x: (work.left + work.right - (width as f32 * size) as i32) / 2, y: (work.top + work.bottom - (height as f32 * size) as i32) / 2 };
                keep_sized(piece, width, height, middle, scale, None, size);
            }
            PostQuitMessage(0);
        }
        WM_TIMER | WM_RBUTTONUP | WM_CLOSE | WM_DISPLAYCHANGE => PostQuitMessage(0),
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

fn wait_in_corner(whole: (Vec<u32>, i32, i32), near: POINT) {
    let (scale, work) = scale_at(near);
    let (piece, width, height) = &whole;
    // Small enough to be out of the way, and never larger than it is.
    let size = (240. * scale / *width as f32).min(160. * scale / *height as f32).min(1.);
    let shot = Shot { press: None, small: Pin { middle: None, drag_base: None, ink: Ink::default(), piece: shrunk(piece, *width, *height, size), width: (*width as f32 * size).round().max(1.) as i32, height: (*height as f32 * size).round().max(1.) as i32, scale, size: 1., alpha: 1., rest: 0, note: None }, whole: Some(whole) };
    let gap = (16. * scale) as i32;
    let at = POINT { x: work.right - gap - shot.small.width, y: work.bottom - gap - shot.small.height };
    unsafe {
        let Ok(instance) = GetModuleHandleW(None) else { return };
        let class = WNDCLASSW { lpfnWndProc: Some(shot_procedure), hInstance: instance.into(), hCursor: LoadCursorW(None, IDC_HAND).unwrap_or_default(), lpszClassName: w!("OneTaskBar.Native.Shot"), ..Default::default() };
        RegisterClassW(&class);
        let style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        let Ok(window) = CreateWindowExW(style, class.lpszClassName, w!("One TaskBar"), WS_POPUP, at.x, at.y, shot.small.width, shot.small.height, None, None, Some(instance.into()), None) else { return };
        let cell = Box::new(RefCell::new(shot));
        SetWindowLongPtrW(window, GWLP_USERDATA, &*cell as *const RefCell<Shot> as isize);
        cell.borrow_mut().small.show(window, at);
        let _ = ShowWindow(window, SW_SHOWNA);
        // The one before makes room.
        let before = SHOT.swap(window.0 as isize, Ordering::AcqRel);
        if before != 0 {
            let _ = PostMessageW(Some(HWND(before as *mut c_void)), WM_CLOSE, WPARAM(0), LPARAM(0));
        }
        SetTimer(Some(window), 1, STAYS, None);
        let mut message = MSG::default();
        while GetMessageW(&mut message, None, 0, 0).0 > 0 {
            DispatchMessageW(&message);
        }
        let _ = SHOT.compare_exchange(window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        let _ = DestroyWindow(window);
    }
}

/// Every pixel is the mean of those it stands for.
pub(crate) fn shrunk(piece: &[u32], width: i32, height: i32, size: f32) -> Vec<u32> {
    let (w, h) = ((width as f32 * size).round().max(1.) as i32, (height as f32 * size).round().max(1.) as i32);
    let mut small = Vec::with_capacity((w * h) as usize);
    for y in 0..h {
        let (top, bottom) = (y * height / h, ((y + 1) * height / h).max(y * height / h + 1));
        for x in 0..w {
            let (left, right) = (x * width / w, ((x + 1) * width / w).max(x * width / w + 1));
            let mut sum = [0u32; 3];
            for line in top..bottom {
                for pixel in &piece[(line * width + left) as usize..(line * width + right) as usize] {
                    for (i, part) in sum.iter_mut().enumerate() {
                        *part += pixel >> (16 - 8 * i) & 0xFF;
                    }
                }
            }
            let count = ((bottom - top) * (right - left)) as u32;
            small.push(sum.iter().fold(0, |all, part| all << 8 | part / count));
        }
    }
    small
}

/// A picture came onto the clipboard. From Windows' screenshot programs (or a key, which leaves no owner) it is shown in
/// the corner for a few seconds: a press keeps it on the screen, the right button sends it away.
#[no_mangle]
pub extern "C" fn otb_shot_copied() {
    // A window's number may go to another thread, the pointer it is made of not.
    let owner = unsafe { GetClipboardOwner() }.unwrap_or_default().0 as isize;
    aside("screenshot", move || {
        let owner = HWND(owner as *mut c_void);
        if !owner.is_invalid() && !program_of(owner).is_some_and(|program| ["snippingtool.exe", "screenclippinghost.exe", "screensketch.exe"].contains(&program.as_str())) {
            return;
        }
        let mut near = POINT::default();
        let _ = unsafe { GetCursorPos(&mut near) };
        if let Some(whole) = (0..5).find_map(|_| crate::clip::picture().or_else(|| { std::thread::sleep(std::time::Duration::from_millis(60)); None })) {
            wait_in_corner(whole, near);
        }
    });
}

/// For the checks: a made-up picture waits in the corner; its window, once it is there.
#[no_mangle]
pub extern "C" fn otb_shot_probe(show: bool) -> *mut c_void {
    if show {
        aside("screenshot", || wait_in_corner(((0..600 * 400).map(|i| if i / 600 < 200 { 0x3478FD } else { 0xF4F6F9 }).collect(), 600, 400), POINT::default()));
    }
    SHOT.load(Ordering::Acquire) as *mut c_void
}

/// A copied text as a note kept on top, near the pointer; `dark`: the app's dark mode.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_pin_text(text: *const u16, len: usize, dark: bool) -> bool {
    let mut near = POINT::default();
    let _ = GetCursorPos(&mut near);
    let (text, scale, id) = (string(text, len), scale_at(near).0, SystemTime::now().duration_since(UNIX_EPOCH).map_or(1, |now| now.as_millis() as u64));
    let gap = (16. * scale) as i32;
    let Some(at) = show_note(Note { id, text: text.clone(), x: near.x + gap, y: near.y + gap, size: 1., alpha: 1., dark }) else { return false };
    notes::put(Note { id, text, x: at.x, y: at.y, size: 1., alpha: 1., dark });
    true
}

/// Shows a note where it was, or as near as the screens of today allow.
fn show_note(mut note: Note) -> Option<POINT> {
    let (scale, work) = scale_at(POINT { x: note.x, y: note.y });
    let (plate, ink) = if note.dark { (0x232B36, 0xF4F6F9) } else { (0xFFF6D6, 0x2B2A22) };
    let (piece, width, height) = paper(&note.text, scale, plate, ink)?;
    let near = |wish: i32, size: i32, low: i32, high: i32| wish.min(high - (size as f32 * note.size) as i32 - 12).max(low + 12);
    let at = POINT { x: near(note.x, width, work.left, work.right), y: near(note.y, height, work.top, work.bottom) };
    (note.x, note.y) = (at.x, at.y);
    keep(piece, width, height, at, scale, Some(note)).then_some(at)
}

/// Keeps the notes in this file and shows those it holds.
///
/// # Safety
/// `path` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_notes_open(path: *const u16, len: usize) -> i32 {
    notes::open(&string(path, len)).into_iter().filter_map(show_note).count() as i32
}

/// For the checks: the newest one's window, null without one.
#[no_mangle]
pub extern "C" fn otb_pin_window() -> *mut c_void {
    LAST.load(Ordering::Acquire) as *mut c_void
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pin(width: i32, height: i32) -> Pin {
        Pin { middle: None, drag_base: None, ink: Ink::default(), piece: vec![0x336699; (width * height) as usize], width, height, scale: 1., size: 1., alpha: 1., rest: 0, note: None }
    }

    #[test]
    fn sizes_stay_in_reach() {
        let mut each = pin(200, 100);
        each.resized(-50);
        assert_eq!(each.shown(), (96, 48));
        each.resized(100);
        assert_eq!(each.shown(), (1200, 600));
        let mut small = pin(20, 10);
        small.resized(-5);
        assert_eq!(small.shown(), (20, 10));
    }

    #[test]
    fn a_note_grows_with_its_text() {
        let (small, w1, h1) = paper("메모", 1., 0xFFF6D6, 0x2B2A22).unwrap();
        let (_, w2, h2) = paper(&"긴 글 ".repeat(80), 1., 0xFFF6D6, 0x2B2A22).unwrap();
        assert!(w2 > w1 && h2 > h1 * 2 && small.len() == (w1 * h1) as usize);
        assert!(small[0] == 0xFFF6D6 && small.iter().any(|pixel| pixel & 0xFF < 0x60) && paper(" \n", 1., 0, 0).is_none());
    }

    #[test]
    fn a_smaller_picture_has_the_mean_colours() {
        assert_eq!(shrunk(&[0x000000, 0x202020, 0x404040, 0x606060], 2, 2, 0.5), [0x303030]);
        assert_eq!(shrunk(&[1, 2, 3, 4], 2, 2, 1.), [1, 2, 3, 4]);
    }

    #[test]
    fn round_corners() {
        let mut canvas = pin(80, 60).draw().unwrap();
        let pixels = canvas.pixels_mut();
        assert_eq!((pixels[0] >> 24, pixels[30 * 80 + 40]), (0, 0xFF336699));
    }
}
