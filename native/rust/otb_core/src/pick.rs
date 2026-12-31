//! "글자 추출", "색 추출", "화면 고정", "화면 자": takes text, a colour, a piece or a size off the screen. The screen stands still while something is picked; the
//! picture stays in this process. Text is read by Windows' own reader (Windows.Media.Ocr), on this PC.

use crate::clip::otb_copy_text;
use crate::ffi::{say, wide, OtbText};
use crate::files::aside;
use crate::window_ops::otb_may_activate;
use core::ffi::c_void;
use std::cell::RefCell;
use std::sync::atomic::{AtomicBool, AtomicIsize, AtomicU32, Ordering};
use std::sync::Mutex;
use std::time::Duration;
use windows::core::{w, PCWSTR};
use windows::Graphics::Imaging::{BitmapPixelFormat, SoftwareBitmap};
use windows::Media::Ocr::OcrEngine;
use windows::Security::Cryptography::CryptographicBuffer;
use windows::Win32::Foundation::{COLORREF, HWND, LPARAM, LRESULT, POINT, RECT, SIZE, WPARAM};
use windows::Win32::Graphics::Gdi::{
    BeginPaint, BitBlt, CreateCompatibleDC, CreateDIBSection, CreateFontW, DeleteDC, DeleteObject, DrawTextW, EndPaint, GdiFlush, GetDC, GetMonitorInfoW, InvalidateRect, MonitorFromPoint, ReleaseDC,
    SelectObject, SetBkMode, SetTextColor, AC_SRC_ALPHA, AC_SRC_OVER, ANTIALIASED_QUALITY, BITMAPINFO, BITMAPINFOHEADER, BLENDFUNCTION, CAPTUREBLT, CLIP_DEFAULT_PRECIS, DEFAULT_CHARSET,
    DIB_RGB_COLORS, DT_CALCRECT, DT_EDITCONTROL, DT_END_ELLIPSIS, DT_NOPREFIX, DT_SINGLELINE, DT_VCENTER, DT_WORDBREAK, HBITMAP, HDC, HGDIOBJ, MONITORINFO, MONITOR_DEFAULTTONEAREST, OUT_DEFAULT_PRECIS, PAINTSTRUCT, ROP_CODE,
    SRCCOPY, TRANSPARENT,
};
use windows::Win32::System::Com::{CoInitializeEx, CoUninitialize, COINIT_MULTITHREADED};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::HiDpi::{GetDpiForMonitor, MDT_EFFECTIVE_DPI};
use windows::Win32::UI::Input::KeyboardAndMouse::{ReleaseCapture, SetCapture, VK_DOWN, VK_ESCAPE, VK_LEFT, VK_RETURN, VK_RIGHT, VK_UP};
use windows::Win32::UI::WindowsAndMessaging::{
    CreateWindowExW, DefWindowProcW, DestroyWindow, DispatchMessageW, GetCursorPos, GetMessageW, GetSystemMetrics, GetWindowLongPtrW, LoadCursorW, PostQuitMessage, RegisterClassW, SetForegroundWindow,
    SetWindowLongPtrW, ShowWindow, TranslateMessage, UpdateLayeredWindow, GWLP_USERDATA, IDC_CROSS, MSG, SM_CXVIRTUALSCREEN, SM_CYVIRTUALSCREEN, SM_XVIRTUALSCREEN, SM_YVIRTUALSCREEN, SW_SHOWNA,
    ULW_ALPHA, WA_INACTIVE, WM_ACTIVATE, WM_CLOSE, WM_ERASEBKGND, WM_KEYDOWN, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_MOUSEMOVE, WM_PAINT, WM_RBUTTONUP, WNDCLASSW, WS_EX_LAYERED, WS_EX_NOACTIVATE,
    WS_EX_TOOLWINDOW, WS_EX_TOPMOST, WS_EX_TRANSPARENT, WS_POPUP,
};

const TEXT: i32 = 0;
const COLOUR: i32 = 1;
const PIN: i32 = 2;
const RULER: i32 = 3;
pub const ACCENT: u32 = 0x2F7FE0;
const PLATE: u32 = 0x1B2430;

static BUSY: AtomicBool = AtomicBool::new(false);
static WINDOW: AtomicIsize = AtomicIsize::new(0);
/// The newest word to the user, and its window for the checks. An older one leaves at once.
static TOLD: AtomicU32 = AtomicU32::new(0);
static TELLING: AtomicIsize = AtomicIsize::new(0);
static FOUND: Mutex<String> = Mutex::new(String::new());

// ---- pixels: 0x00RRGGBB, or with alpha in the top byte ----

/// A picture GDI draws into and this code reads and writes.
pub struct Canvas {
    pub dc: HDC,
    bitmap: HBITMAP,
    old: HGDIOBJ,
    bits: *mut u32,
    pub width: i32,
    pub height: i32,
}

impl Canvas {
    pub fn new(width: i32, height: i32) -> Option<Canvas> {
        if width <= 0 || height <= 0 {
            return None;
        }
        unsafe {
            let header = BITMAPINFOHEADER { biSize: size_of::<BITMAPINFOHEADER>() as u32, biWidth: width, biHeight: -height, biPlanes: 1, biBitCount: 32, ..Default::default() };
            let mut bits: *mut c_void = core::ptr::null_mut();
            let dc = CreateCompatibleDC(None);
            if dc.is_invalid() {
                return None;
            }
            let Ok(bitmap) = CreateDIBSection(Some(dc), &BITMAPINFO { bmiHeader: header, ..Default::default() }, DIB_RGB_COLORS, &mut bits, None, 0) else {
                let _ = DeleteDC(dc);
                return None;
            };
            if bits.is_null() {
                let _ = DeleteObject(bitmap.into());
                let _ = DeleteDC(dc);
                return None;
            }
            let old = SelectObject(dc, bitmap.into());
            Some(Canvas { dc, bitmap, old, bits: bits as *mut u32, width, height })
        }
    }

    fn pixels(&self) -> &[u32] {
        unsafe { core::slice::from_raw_parts(self.bits, (self.width * self.height) as usize) }
    }

    pub fn pixels_mut(&mut self) -> &mut [u32] {
        unsafe { core::slice::from_raw_parts_mut(self.bits, (self.width * self.height) as usize) }
    }

    fn clip(&self, r: RECT) -> RECT {
        RECT { left: r.left.max(0), top: r.top.max(0), right: r.right.min(self.width), bottom: r.bottom.min(self.height) }
    }

    fn copy(&mut self, from: &[u32], area: RECT) {
        let (area, width) = (self.clip(area), self.width as usize);
        if area.right <= area.left {
            return;
        }
        for y in area.top..area.bottom {
            let row = y as usize * width;
            let span = row + area.left as usize..row + area.right as usize;
            self.pixels_mut()[span.clone()].copy_from_slice(&from[span]);
        }
    }

    /// Lays `colour` over the picture where `cover` says how much (0 to 1).
    fn lay(&mut self, area: RECT, colour: u32, cover: impl Fn(f32, f32) -> f32) {
        let (area, width) = (self.clip(area), self.width as usize);
        for y in area.top..area.bottom {
            for x in area.left..area.right {
                let much = cover(x as f32 + 0.5, y as f32 + 0.5);
                if much > 0. {
                    let at = &mut self.pixels_mut()[y as usize * width + x as usize];
                    *at = mix(*at, colour, much.min(1.));
                }
            }
        }
    }
}

impl Drop for Canvas {
    fn drop(&mut self) {
        unsafe {
            SelectObject(self.dc, self.old);
            let _ = DeleteObject(self.bitmap.into());
            let _ = DeleteDC(self.dc);
        }
    }
}

pub fn mix(under: u32, over: u32, much: f32) -> u32 {
    let part = |shift: u32| {
        let (a, b) = ((under >> shift & 255) as f32, (over >> shift & 255) as f32);
        ((a + (b - a) * much + 0.5) as u32) << shift
    };
    part(16) | part(8) | part(0)
}

/// How far a point is outside a rounded box; negative inside.
pub fn beyond(x: f32, y: f32, r: RECT, radius: f32) -> f32 {
    let (cx, cy) = ((r.left + r.right) as f32 / 2., (r.top + r.bottom) as f32 / 2.);
    let dx = (x - cx).abs() - (r.right - r.left) as f32 / 2. + radius;
    let dy = (y - cy).abs() - (r.bottom - r.top) as f32 / 2. + radius;
    dx.max(0.).hypot(dy.max(0.)) + dx.max(dy).min(0.) - radius
}

pub fn inside(distance: f32) -> f32 {
    (0.5 - distance).clamp(0., 1.)
}

// ---- a dark pill with words, and a colour in front of them ----

pub struct Font(HGDIOBJ);

impl Font {
    pub fn new(scale: f32) -> Font {
        let height = -(14. * scale).round() as i32;
        Font(unsafe { CreateFontW(height, 0, 0, 0, 600, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, 0, w!("Malgun Gothic")) }.into())
    }
}

impl Drop for Font {
    fn drop(&mut self) {
        let _ = unsafe { DeleteObject(self.0) };
    }
}

/// A text on a plate of its own, in several lines when it is long; the pixels and their size. For at most 2000 letters.
pub fn paper(words: &str, scale: f32, colour: u32, ink: u32) -> Option<(Vec<u32>, i32, i32)> {
    let mut text: Vec<u16> = words.trim_end().chars().take(2000).collect::<String>().replace('\t', "    ").encode_utf16().collect();
    if text.is_empty() {
        return None;
    }
    let (font, side) = (Font::new(scale), (18. * scale) as i32);
    let how = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;
    let mut size = RECT { right: (360. * scale) as i32, ..Default::default() };
    let probe = Canvas::new(1, 1)?;
    unsafe {
        let old = SelectObject(probe.dc, font.0);
        DrawTextW(probe.dc, &mut text, &mut size, how | DT_CALCRECT);
        SelectObject(probe.dc, old);
    }
    let (width, height) = (size.right + side * 2, size.bottom.min((640. * scale) as i32) + side * 2);
    let mut canvas = Canvas::new(width, height)?;
    canvas.pixels_mut().fill(colour);
    unsafe {
        let old = SelectObject(canvas.dc, font.0);
        SetBkMode(canvas.dc, TRANSPARENT);
        SetTextColor(canvas.dc, COLORREF((ink & 0xFF) << 16 | ink & 0xFF00 | ink >> 16 & 0xFF));
        DrawTextW(canvas.dc, &mut text, &mut RECT { left: side, top: side, right: width - side, bottom: height - side }, how);
        SelectObject(canvas.dc, old);
        let _ = GdiFlush();
    }
    Some((canvas.pixels().iter().map(|pixel| pixel & 0xFFFFFF).collect(), width, height))
}

fn pill_size(dc: HDC, font: &Font, words: &str, swatch: bool, scale: f32, most: i32) -> (i32, i32) {
    let mut text: Vec<u16> = words.encode_utf16().collect();
    let mut box_ = RECT::default();
    unsafe {
        let old = SelectObject(dc, font.0);
        DrawTextW(dc, &mut text, &mut box_, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
    }
    let side = (16. * scale) as i32;
    let extra = if swatch { (26. * scale) as i32 } else { 0 };
    ((box_.right + side * 2 + extra).min(most), (36. * scale) as i32)
}

fn draw_pill(canvas: &mut Canvas, font: &Font, words: &str, swatch: Option<u32>, scale: f32, at: RECT) {
    let radius = (at.bottom - at.top) as f32 / 2.;
    canvas.lay(at, PLATE, |x, y| inside(beyond(x, y, at, radius)));
    let side = (16. * scale) as i32;
    let mut line = RECT { left: at.left + side, right: at.right - side / 2, ..at };
    if let Some(colour) = swatch {
        let edge = (18. * scale) as i32;
        let top = (at.top + at.bottom - edge) / 2;
        let spot = RECT { left: at.left + side - (4. * scale) as i32, top, right: at.left + side - (4. * scale) as i32 + edge, bottom: top + edge };
        canvas.lay(RECT { left: spot.left - 1, top: spot.top - 1, right: spot.right + 1, bottom: spot.bottom + 1 }, 0xFFFFFF, |x, y| 0.6 * inside(beyond(x, y, spot, 6. * scale) - 1.));
        canvas.lay(spot, colour, |x, y| inside(beyond(x, y, spot, 6. * scale)));
        line.left += (22. * scale) as i32;
    }
    let mut text: Vec<u16> = words.encode_utf16().collect();
    unsafe {
        let old = SelectObject(canvas.dc, font.0);
        SetBkMode(canvas.dc, TRANSPARENT);
        SetTextColor(canvas.dc, COLORREF(0xFFFFFF));
        DrawTextW(canvas.dc, &mut text, &mut line, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(canvas.dc, old);
        let _ = GdiFlush();
    }
}

pub fn scale_at(point: POINT) -> (f32, RECT) {
    unsafe {
        let monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
        let (mut x, mut y) = (96, 96);
        let _ = GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &mut x, &mut y);
        let mut info = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
        let _ = GetMonitorInfoW(monitor, &mut info);
        (x as f32 / 96., info.rcWork)
    }
}

// ---- picking ----

struct Pick {
    mode: i32,
    lang: i32,
    probe: bool,
    origin: POINT,
    shot: Vec<u32>,
    base: Vec<u32>, // what lies under the drawing: the shot, darker while text is picked
    canvas: Canvas,
    font: Font,
    scale: f32,
    cursor: POINT,
    from: Option<POINT>,
    dirty: RECT,
    done: Option<RECT>, // what was picked: a box, or one point
}

fn size_words(area: RECT) -> String {
    format!("{} × {}", area.right - area.left, area.bottom - area.top)
}

fn ordered(a: POINT, b: POINT) -> RECT {
    RECT { left: a.x.min(b.x), top: a.y.min(b.y), right: a.x.max(b.x), bottom: a.y.max(b.y) }
}

fn both(a: RECT, b: RECT) -> RECT {
    if a.right <= a.left {
        return b;
    }
    if b.right <= b.left {
        return a;
    }
    RECT { left: a.left.min(b.left), top: a.top.min(b.top), right: a.right.max(b.right), bottom: a.bottom.max(b.bottom) }
}

impl Pick {
    fn colour(&self) -> u32 {
        let (x, y) = (self.cursor.x.clamp(0, self.canvas.width - 1), self.cursor.y.clamp(0, self.canvas.height - 1));
        self.shot[(y * self.canvas.width + x) as usize] & 0xFFFFFF
    }

    /// Beside the pointer, on whichever side there is room.
    fn beside(&self, width: i32, height: i32) -> RECT {
        let gap = (22. * self.scale) as i32;
        let screen = scale_at(POINT { x: self.cursor.x + self.origin.x, y: self.cursor.y + self.origin.y }).1;
        let (right, bottom) = (screen.right - self.origin.x, screen.bottom - self.origin.y);
        let left = if self.cursor.x + gap + width <= right { self.cursor.x + gap } else { self.cursor.x - gap - width };
        let top = if self.cursor.y + gap + height <= bottom { self.cursor.y + gap } else { self.cursor.y - gap - height };
        RECT { left, top, right: left + width, bottom: top + height }
    }

    /// Draws what changed; answers the part of the window to show again.
    fn draw(&mut self) -> RECT {
        let before = self.dirty;
        let base = core::mem::take(&mut self.base);
        self.canvas.copy(&base, before);
        self.base = base;
        let now = if self.mode == COLOUR { self.draw_glass() } else { self.draw_box() };
        self.dirty = self.canvas.clip(now);
        both(before, self.dirty)
    }

    fn draw_box(&mut self) -> RECT {
        let edge = (2. * self.scale).round().max(1.) as i32;
        if let Some(from) = self.from {
            let area = ordered(from, self.cursor);
            let shot = core::mem::take(&mut self.shot);
            self.canvas.copy(&shot, area);
            self.shot = shot;
            let around = RECT { left: area.left - edge, top: area.top - edge, right: area.right + edge, bottom: area.bottom + edge };
            for side in [
                RECT { bottom: area.top, ..around },
                RECT { top: area.bottom, ..around },
                RECT { right: area.left, ..around },
                RECT { left: area.right, ..around },
            ] {
                self.canvas.lay(side, ACCENT, |_, _| 1.);
            }
            if self.mode != RULER {
                return around;
            }
            let words = size_words(area);
            let (width, height) = pill_size(self.canvas.dc, &self.font, &words, false, self.scale, 2000);
            let at = self.beside(width, height);
            draw_pill(&mut self.canvas, &self.font, &words, None, self.scale, at);
            return both(around, at);
        }
        let words = if self.mode == PIN {
            say(self.lang, ["고정할 곳을 끌어서 고르세요 · Esc 취소", "Drag over the piece to keep · Esc to cancel", "固定する範囲をドラッグ · Esc で中止", "拖动选择要置顶的区域 · Esc 取消"])
        } else if self.mode == RULER {
            say(self.lang, ["잴 곳을 끌어서 고르세요 · Esc 취소", "Drag over what to measure · Esc to cancel", "測る範囲をドラッグ · Esc で中止", "拖动选择要测量的区域 · Esc 取消"])
        } else {
            say(self.lang, ["글자가 있는 곳을 끌어서 고르세요 · Esc 취소", "Drag over the text · Esc to cancel", "文字の範囲をドラッグ · Esc で中止", "拖动选择文字区域 · Esc 取消"])
        };
        let (width, height) = pill_size(self.canvas.dc, &self.font, words, false, self.scale, 2000);
        let at = self.beside(width, height);
        draw_pill(&mut self.canvas, &self.font, words, None, self.scale, at);
        at
    }

    fn draw_glass(&mut self) -> RECT {
        const CELLS: i32 = 11;
        let cell = (12. * self.scale).round() as i32;
        let size = cell * CELLS;
        let words = format!("#{:06X}", self.colour());
        let (width, height) = pill_size(self.canvas.dc, &self.font, &words, true, self.scale, 2000);
        let gap = (8. * self.scale) as i32;
        let whole = self.beside(size.max(width), size + gap + height);
        let left = whole.left + (whole.right - whole.left - size) / 2;
        let round = RECT { left, top: whole.top, right: left + size, bottom: whole.top + size };
        let radius = size as f32 / 2.;
        let (screen_w, screen_h) = (self.canvas.width, self.canvas.height);
        // The pixels around the pointer, enlarged.
        for y in 0..size {
            for x in 0..size {
                let much = inside(beyond((round.left + x) as f32 + 0.5, (round.top + y) as f32 + 0.5, round, radius));
                let (to_x, to_y) = (round.left + x, round.top + y);
                if much <= 0. || to_x < 0 || to_y < 0 || to_x >= screen_w || to_y >= screen_h {
                    continue;
                }
                let from_x = (self.cursor.x + x / cell - CELLS / 2).clamp(0, screen_w - 1);
                let from_y = (self.cursor.y + y / cell - CELLS / 2).clamp(0, screen_h - 1);
                let colour = self.shot[(from_y * screen_w + from_x) as usize] & 0xFFFFFF;
                let at = &mut self.canvas.pixels_mut()[(to_y * screen_w + to_x) as usize];
                *at = mix(*at, colour, much);
            }
        }
        let line = 3. * self.scale;
        let outer = RECT { left: round.left - 2, top: round.top - 2, right: round.right + 2, bottom: round.bottom + 2 };
        self.canvas.lay(outer, 0xFFFFFF, |x, y| {
            let far = beyond(x, y, round, radius);
            inside(far) * inside(-far - line)
        });
        let middle = RECT { left: round.left + cell * (CELLS / 2), top: round.top + cell * (CELLS / 2), right: round.left + cell * (CELLS / 2 + 1), bottom: round.top + cell * (CELLS / 2 + 1) };
        for (grow, colour) in [(2, 0x000000), (1, 0xFFFFFF)] {
            let ring = RECT { left: middle.left - grow, top: middle.top - grow, right: middle.right + grow, bottom: middle.bottom + grow };
            self.canvas.lay(ring, colour, |x, y| {
                let within = x > (ring.left + 1) as f32 && x < (ring.right - 1) as f32 && y > (ring.top + 1) as f32 && y < (ring.bottom - 1) as f32;
                if within { 0. } else { 1. }
            });
        }
        let start = whole.left + (whole.right - whole.left - width) / 2;
        let label = RECT { left: start, top: round.bottom + gap, right: start + width, bottom: round.bottom + gap + height };
        let colour = self.colour();
        draw_pill(&mut self.canvas, &self.font, &words, Some(colour), self.scale, label);
        both(outer, label)
    }

    fn moved(&mut self, window: HWND, to: POINT) {
        self.cursor = POINT { x: to.x.clamp(0, self.canvas.width - 1), y: to.y.clamp(0, self.canvas.height - 1) };
        let show = self.draw();
        let _ = unsafe { InvalidateRect(Some(window), Some(&show), false) };
    }
}

fn point(value: LPARAM) -> POINT {
    POINT { x: i32::from(value.0 as u16 as i16), y: i32::from((value.0 >> 16) as u16 as i16) }
}

unsafe extern "system" fn procedure(window: HWND, message: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    let Some(cell) = (GetWindowLongPtrW(window, GWLP_USERDATA) as *const RefCell<Pick>).as_ref() else { return DefWindowProcW(window, message, w, l) };
    let end = |done: Option<RECT>| {
        // Letting the pointer go and closing send messages of their own; the first end counts.
        if let Ok(mut pick) = cell.try_borrow_mut() {
            pick.done = done;
        }
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        let _ = ReleaseCapture();
        PostQuitMessage(0);
    };
    match message {
        WM_PAINT => {
            let mut paint = PAINTSTRUCT::default();
            let dc = BeginPaint(window, &mut paint);
            let r = paint.rcPaint;
            if let Ok(pick) = cell.try_borrow() {
                let _ = BitBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, Some(pick.canvas.dc), r.left, r.top, SRCCOPY);
            }
            let _ = EndPaint(window, &paint);
        }
        WM_ERASEBKGND => return LRESULT(1),
        WM_MOUSEMOVE => { if let Ok(mut pick) = cell.try_borrow_mut() { pick.moved(window, point(l)); } }
        WM_LBUTTONDOWN => {
            let capture = cell.try_borrow_mut().ok().is_some_and(|mut pick| {
                pick.moved(window, point(l));
                if pick.mode != COLOUR {
                    pick.from = Some(pick.cursor);
                    true
                } else {
                    false
                }
            });
            if capture {
                SetCapture(window);
                if let Ok(mut pick) = cell.try_borrow_mut() { pick.moved(window, point(l)); }
            }
        }
        WM_LBUTTONUP => {
            enum UpAct { Done(RECT), ReleaseRedraw, None }
            let act = cell.try_borrow_mut().ok().map_or(UpAct::None, |mut pick| {
                pick.moved(window, point(l));
                if pick.mode == COLOUR {
                    let at = pick.cursor;
                    UpAct::Done(RECT { left: at.x, top: at.y, right: at.x + 1, bottom: at.y + 1 })
                } else if let Some(from) = pick.from.take() {
                    let area = ordered(from, pick.cursor);
                    // A line can be measured; the others need some room.
                    let least = if pick.mode == RULER { 0 } else { 8 };
                    let (wide, high) = (area.right - area.left, area.bottom - area.top);
                    if wide >= least && high >= least && wide.max(high) >= 3 {
                        UpAct::Done(area)
                    } else {
                        UpAct::ReleaseRedraw
                    }
                } else {
                    UpAct::None
                }
            });
            match act {
                UpAct::Done(area) => end(Some(area)),
                UpAct::ReleaseRedraw => {
                    // A press without a drag picks nothing: the hint comes back.
                    let _ = ReleaseCapture();
                    if let Ok(mut pick) = cell.try_borrow_mut() { pick.moved(window, point(l)); }
                }
                UpAct::None => {}
            }
        }
        WM_KEYDOWN => {
            enum KeyAct { None, End(Option<RECT>) }
            let act = cell.try_borrow_mut().ok().map_or(KeyAct::None, |mut pick| {
                let code = w.0 as u16;
                let step = |x: i32, y: i32| POINT { x: pick.cursor.x + x, y: pick.cursor.y + y };
                if code == VK_ESCAPE.0 {
                    KeyAct::End(None)
                } else if code == VK_RETURN.0 && pick.mode == COLOUR {
                    let at = pick.cursor;
                    KeyAct::End(Some(RECT { left: at.x, top: at.y, right: at.x + 1, bottom: at.y + 1 }))
                } else if pick.mode == COLOUR {
                    let to = match code {
                        c if c == VK_LEFT.0 => step(-1, 0),
                        c if c == VK_RIGHT.0 => step(1, 0),
                        c if c == VK_UP.0 => step(0, -1),
                        c if c == VK_DOWN.0 => step(0, 1),
                        _ => return KeyAct::None,
                    };
                    pick.moved(window, to);
                    KeyAct::None
                } else {
                    KeyAct::None
                }
            });
            if let KeyAct::End(done) = act {
                end(done);
            }
        }
        WM_RBUTTONUP | WM_CLOSE => end(None),
        WM_ACTIVATE if w.0 as u32 & 0xFFFF == WA_INACTIVE => {
            let probe = cell.try_borrow().ok().is_some_and(|pick| pick.probe);
            if !probe {
                end(None);
            }
        }
        _ => return DefWindowProcW(window, message, w, l),
    }
    LRESULT(0)
}

/// The whole desktop as it is now.
fn screen() -> Option<(POINT, Canvas)> {
    unsafe {
        let (x, y) = (GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN));
        let canvas = Canvas::new(GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN))?;
        let from = GetDC(None);
        let done = BitBlt(canvas.dc, 0, 0, canvas.width, canvas.height, Some(from), x, y, ROP_CODE(SRCCOPY.0 | CAPTUREBLT.0));
        ReleaseDC(None, from);
        let _ = GdiFlush();
        done.is_ok().then_some((POINT { x, y }, canvas))
    }
}

fn darker(shot: &[u32]) -> Vec<u32> {
    // Six tenths of each part, without leaving integers.
    shot.iter().map(|p| ((p & 0xFF00FF) * 154 >> 8 & 0xFF00FF) | ((p & 0xFF00) * 154 >> 8 & 0xFF00)).collect()
}

fn choose(mode: i32, lang: i32, probe: bool) -> Option<(Pick, RECT)> {
    let (origin, canvas) = screen()?;
    let shot = canvas.pixels().to_vec();
    let base = if mode == TEXT || mode == PIN { darker(&shot) } else { shot.clone() };
    let mut cursor = POINT::default();
    let _ = unsafe { GetCursorPos(&mut cursor) };
    let scale = scale_at(cursor).0;
    let whole = RECT { left: 0, top: 0, right: canvas.width, bottom: canvas.height };
    cursor = POINT { x: cursor.x - origin.x, y: cursor.y - origin.y };
    let mut pick = Pick { mode, lang, probe, origin, shot, base, canvas, font: Font::new(scale), scale, cursor, from: None, dirty: whole, done: None };
    pick.draw();
    let cell = Box::new(RefCell::new(pick));
    unsafe {
        let instance = GetModuleHandleW(None).ok()?;
        let class = WNDCLASSW { lpfnWndProc: Some(procedure), hInstance: instance.into(), hCursor: LoadCursorW(None, IDC_CROSS).ok()?, lpszClassName: w!("OneTaskBar.Native.Pick"), ..Default::default() };
        RegisterClassW(&class);
        let window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, class.lpszClassName, w!("One TaskBar"), WS_POPUP, origin.x, origin.y, whole.right, whole.bottom, None, None, Some(instance.into()), None).ok()?;
        SetWindowLongPtrW(window, GWLP_USERDATA, &*cell as *const RefCell<Pick> as isize);
        let _ = ShowWindow(window, SW_SHOWNA);
        if !probe {
            otb_may_activate();
            let _ = SetForegroundWindow(window);
        }
        WINDOW.store(window.0 as isize, Ordering::Release);
        let mut message = MSG::default();
        while GetMessageW(&mut message, None, 0, 0).0 > 0 {
            let _ = TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        WINDOW.store(0, Ordering::Release);
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        let _ = DestroyWindow(window);
    }
    let pick = cell.into_inner();
    let done = pick.done?;
    Some((pick, done))
}

// ---- reading ----

/// The part of the picture, twice as large when it is small: the reader wants letters of some height.
fn enlarged(shot: &[u32], width: i32, area: RECT, most: i32) -> (Vec<u8>, i32, i32) {
    let (w, h) = (area.right - area.left, area.bottom - area.top);
    let twice = w * 2 <= most.min(3000) && h * 2 <= most.min(3000);
    let step = if twice { 0.5f32 } else { 1. };
    let (out_w, out_h) = if twice { (w * 2, h * 2) } else { (w.min(most), h.min(most)) };
    let mut out = Vec::with_capacity((out_w * out_h * 4) as usize);
    let at = |x: i32, y: i32| shot[((area.top + y.clamp(0, h - 1)) * width + area.left + x.clamp(0, w - 1)) as usize];
    for y in 0..out_h {
        let fy = ((y as f32 + 0.5) * step - 0.5).max(0.);
        for x in 0..out_w {
            let fx = ((x as f32 + 0.5) * step - 0.5).max(0.);
            let (x0, y0) = (fx as i32, fy as i32);
            let top = mix(at(x0, y0), at(x0 + 1, y0), fx.fract());
            let low = mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx.fract());
            out.extend_from_slice(&(mix(top, low, fy.fract()) | 0xFF000000).to_le_bytes());
        }
    }
    (out, out_w, out_h)
}

/// Words with spaces between, but none between Chinese and Japanese letters, which are read one by one.
fn line(words: &[String]) -> String {
    let close = |c: Option<char>| c.is_some_and(|c| matches!(c, '\u{3000}'..='\u{30FF}' | '\u{3400}'..='\u{9FFF}' | '\u{FF00}'..='\u{FFEF}'));
    let mut out = String::new();
    for word in words {
        if !out.is_empty() && !(close(out.chars().last()) && close(word.chars().next())) {
            out.push(' ');
        }
        out += word;
    }
    out
}

fn read_text(shot: &[u32], width: i32, area: RECT) -> windows::core::Result<String> {
    let engine = OcrEngine::TryCreateFromUserProfileLanguages()?;
    let most = OcrEngine::MaxImageDimension()? as i32;
    let (bytes, w, h) = enlarged(shot, width, area, most);
    let picture = SoftwareBitmap::CreateCopyFromBuffer(&CryptographicBuffer::CreateFromByteArray(&bytes)?, BitmapPixelFormat::Bgra8, w, h)?;
    let result = engine.RecognizeAsync(&picture)?.join()?;
    let mut lines = Vec::new();
    for each in result.Lines()? {
        let words = each.Words()?.into_iter().map(|word| Ok(word.Text()?.to_string())).collect::<windows::core::Result<Vec<_>>>()?;
        lines.push(line(&words));
    }
    Ok(lines.join("\r\n"))
}

// ---- what came of it ----

/// A pill at the bottom of the screen for a moment; it takes no press.
pub fn tell(words: &str, swatch: Option<u32>, near: POINT, milliseconds: u64) {
    let turn = TOLD.fetch_add(1, Ordering::AcqRel) + 1;
    let newest = || TOLD.load(Ordering::Acquire) == turn;
    let (scale, work) = scale_at(near);
    let font = Font::new(scale);
    let most = ((work.right - work.left) as f32 * 0.6) as i32;
    let screen = unsafe { GetDC(None) };
    let (width, height) = pill_size(screen, &font, words, swatch.is_some(), scale, most);
    unsafe { ReleaseDC(None, screen) };
    if let Some(mut canvas) = Canvas::new(width, height) {
        let whole = RECT { left: 0, top: 0, right: width, bottom: height };
        canvas.pixels_mut().fill(PLATE);
        draw_pill(&mut canvas, &font, words, swatch, scale, whole);
        for (i, pixel) in canvas.pixels_mut().iter_mut().enumerate() {
            let (x, y) = (i as i32 % width, i as i32 / width);
            let much = inside(beyond(x as f32 + 0.5, y as f32 + 0.5, whole, height as f32 / 2.)) * 0.96;
            *pixel = mix(0, *pixel, much) | ((much * 255. + 0.5) as u32) << 24;
        }
        unsafe {
            let at = POINT { x: (work.left + work.right - width) / 2, y: work.bottom - height - (24. * scale) as i32 };
            let style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
            if let Ok(window) = CreateWindowExW(style, w!("STATIC"), PCWSTR::null(), WS_POPUP, at.x, at.y, width, height, None, None, None, None) {
                let _ = ShowWindow(window, SW_SHOWNA);
                let show = |alpha: u8| {
                    let blend = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, SourceConstantAlpha: alpha, AlphaFormat: AC_SRC_ALPHA as u8, ..Default::default() };
                    let _ = UpdateLayeredWindow(window, None, Some(&at), Some(&SIZE { cx: width, cy: height }), Some(canvas.dc), Some(&POINT::default()), COLORREF(0), Some(&blend), ULW_ALPHA);
                    std::thread::sleep(Duration::from_millis(16));
                };
                TELLING.store(window.0 as isize, Ordering::Release);
                (1..=8).for_each(|n| show((n * 255 / 8) as u8));
                (0..milliseconds / 40).take_while(|_| newest()).for_each(|_| std::thread::sleep(Duration::from_millis(40)));
                (0..8).rev().take_while(|_| newest()).for_each(|n| show((n * 255 / 8) as u8));
                let _ = TELLING.compare_exchange(window.0 as isize, 0, Ordering::AcqRel, Ordering::Relaxed);
                let _ = DestroyWindow(window);
            }
        }
    }
}

fn work(mode: i32, lang: i32, probe: bool) {
    let com = unsafe { CoInitializeEx(None, COINIT_MULTITHREADED) }.is_ok();
    if let Some((pick, area)) = choose(mode, lang, probe) {
        let near = POINT { x: pick.cursor.x + pick.origin.x, y: pick.cursor.y + pick.origin.y };
        let (copied, words, swatch) = if mode == TEXT {
            match read_text(&pick.shot, pick.canvas.width, area) {
                Ok(text) if !text.trim().is_empty() => {
                    let first = text.lines().next().unwrap_or_default().to_string();
                    let label = say(lang, ["글자 복사됨", "Text copied", "文字をコピーしました", "已复制文字"]);
                    (text, format!("{label} · {first}"), None)
                }
                Ok(_) => (String::new(), say(lang, ["읽을 수 있는 글자가 없습니다", "No text found there", "読み取れる文字がありません", "没有可识别的文字"]).into(), None),
                Err(_) => (String::new(), say(lang, ["Windows의 글자 인식을 쓸 수 없습니다", "Windows can’t read text on this PC", "Windows の文字認識を使えません", "无法使用 Windows 文字识别"]).into(), None),
            }
        } else if mode == RULER {
            let size = size_words(area);
            (size.clone(), format!("{size} {}", say(lang, ["복사됨", "copied", "をコピーしました", "已复制"])), None)
        } else if mode == PIN {
            let (width, height) = (area.right - area.left, area.bottom - area.top);
            let row = |y: i32| ((area.top + y) * pick.canvas.width + area.left) as usize;
            let piece: Vec<u32> = (0..height).flat_map(|y| pick.shot[row(y)..row(y) + width as usize].iter().map(|p| p & 0xFFFFFF)).collect();
            let at = POINT { x: area.left + pick.origin.x, y: area.top + pick.origin.y };
            let kept = crate::pin::keep(piece, width, height, at, pick.scale, None);
            let words = if kept {
                say(lang, ["고정했습니다 · 오른쪽 클릭으로 닫기", "Kept on top · right-click to close", "固定しました · 右クリックで閉じる", "已置顶 · 右键单击关闭"])
            } else {
                say(lang, ["더 고정할 수 없습니다", "No more can be kept", "これ以上固定できません", "无法再置顶"])
            };
            (String::new(), words.into(), None)
        } else {
            let colour = pick.colour();
            let code = format!("#{colour:06X}");
            (code.clone(), format!("{code} {}", say(lang, ["복사됨", "copied", "をコピーしました", "已复制"])), Some(colour))
        };
        drop(pick);
        if probe {
            *FOUND.lock().unwrap_or_else(|broken| broken.into_inner()) = copied;
        } else if !copied.is_empty() {
            let text = wide(&copied);
            unsafe { otb_copy_text(text.as_ptr(), text.len() - 1, false) };
        }
        tell(&words, swatch, near, if probe { 400 } else { 1700 });
    }
    if com {
        unsafe { CoUninitialize() };
    }
}

fn start(mode: i32, lang: i32, probe: bool) -> bool {
    if BUSY.swap(true, Ordering::AcqRel) {
        return false;
    }
    let started = aside("screen pick", move || {
        // The panel it was asked for in goes away first.
        std::thread::sleep(Duration::from_millis(if probe { 0 } else { 320 }));
        work(mode, lang, probe);
        BUSY.store(false, Ordering::Release);
    });
    if !started {
        BUSY.store(false, Ordering::Release);
    }
    started
}

/// Mode 0 reads text, 1 takes a colour, 2 keeps a piece on top, 3 measures. One at a time.
#[no_mangle]
pub extern "C" fn otb_pick_start(mode: i32, lang: i32) {
    start(mode, lang, false);
}

/// For the checks: the same without the keyboard focus and the clipboard; what was picked is in `otb_pick_found`.
#[no_mangle]
pub extern "C" fn otb_pick_probe(mode: i32, lang: i32) -> bool {
    FOUND.lock().unwrap_or_else(|broken| broken.into_inner()).clear();
    start(mode, lang, true)
}

#[no_mangle]
pub extern "C" fn otb_pick_window() -> *mut c_void {
    WINDOW.load(Ordering::Acquire) as *mut c_void
}

#[no_mangle]
pub extern "C" fn otb_tell_window() -> *mut c_void {
    TELLING.load(Ordering::Acquire) as *mut c_void
}

#[no_mangle]
pub extern "C" fn otb_pick_busy() -> bool {
    BUSY.load(Ordering::Acquire)
}

#[no_mangle]
pub extern "C" fn otb_pick_found() -> OtbText {
    FOUND.lock().unwrap_or_else(|broken| broken.into_inner()).as_str().into()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn small_pieces() {
        assert_eq!((mix(0x000000, 0xFFFFFF, 0.5), mix(0x102030, 0xFFFFFF, 0.)), (0x808080, 0x102030));
        assert_eq!(darker(&[0xFFFFFFFF, 0]), [0x999999, 0]);
        let box_ = RECT { left: 0, top: 0, right: 100, bottom: 40 };
        assert!(beyond(50., 20., box_, 20.) < 0. && beyond(0.5, 0.5, box_, 20.) > 0.);
        assert_eq!(ordered(POINT { x: 9, y: 1 }, POINT { x: 2, y: 5 }), RECT { left: 2, top: 1, right: 9, bottom: 5 });
        let words = |all: &[&str]| line(&all.iter().map(|w| w.to_string()).collect::<Vec<_>>());
        assert_eq!((words(&["안녕", "world"]).as_str(), words(&["日", "本", "PC"]).as_str()), ("안녕 world", "日本 PC"));
    }

    #[test]
    fn drawn_words_are_read() {
        let mut canvas = Canvas::new(520, 80).unwrap();
        canvas.pixels_mut().fill(0xFFFFFF);
        let font = Font::new(1.4);
        let mut text: Vec<u16> = "One TaskBar 2026".encode_utf16().collect();
        unsafe {
            SelectObject(canvas.dc, font.0);
            SetTextColor(canvas.dc, COLORREF(0));
            DrawTextW(canvas.dc, &mut text, &mut RECT { left: 20, top: 0, right: 500, bottom: 80 }, DT_SINGLELINE | DT_VCENTER);
            let _ = GdiFlush();
            let _ = CoInitializeEx(None, COINIT_MULTITHREADED);
        }
        // A PC without a reader for its languages has nothing to check.
        if let Ok(read) = read_text(canvas.pixels(), 520, RECT { left: 0, top: 0, right: 520, bottom: 80 }) {
            assert!(read.contains("2026"), "{read}");
        }
    }
}
