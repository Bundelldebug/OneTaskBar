use crate::{
    guard::{self, Guard},
    model::Options,
};
use std::{
    mem::size_of,
    ptr::null_mut,
    time::{Duration, Instant},
};
use windows_sys::Win32::{
    Foundation::*,
    UI::{HiDpi::*, Shell::*, WindowsAndMessaging::*},
};

pub const NOTIFY: u32 = WM_APP + 10;
pub const REFLOW: u32 = WM_APP + 11;
pub const RESTART: u32 = WM_APP + 12;
pub type Bounds = [i32; 4];

#[derive(Default)]
struct Band {
    hwnd: HWND,
    rect: Bounds,
    edge: u32,
}
fn data(hwnd: HWND) -> APPBARDATA {
    APPBARDATA {
        cbSize: size_of::<APPBARDATA>() as u32,
        hWnd: hwnd,
        uCallbackMessage: NOTIFY,
        ..Default::default()
    }
}
impl Band {
    fn release(&mut self) {
        if !self.hwnd.is_null() {
            let hwnd = std::mem::replace(&mut self.hwnd, null_mut());
            unsafe {
                SHAppBarMessage(ABM_REMOVE, &mut data(hwnd));
            }
            self.rect = [0; 4];
        }
    }
    fn reserve(&mut self, hwnd: HWND, edge: u32, height: i32, screen: Bounds) -> Option<Bounds> {
        if height <= 0 {
            self.release();
            return None;
        }
        let [_, _, w, h] = screen;
        let mut query = data(hwnd);
        if self.edge != edge {
            self.release();
        }
        unsafe {
            if self.hwnd.is_null() {
                if SHAppBarMessage(ABM_NEW, &mut query) == 0 {
                    return None;
                }
                self.hwnd = hwnd;
                self.edge = edge;
            }
            query.uEdge = edge;
            query.rc = RECT {
                left: 0,
                top: if edge == ABE_TOP { 0 } else { h - height },
                right: w,
                bottom: if edge == ABE_TOP { height } else { h },
            };
            if SHAppBarMessage(ABM_QUERYPOS, &mut query) == 0 {
                self.release();
                return None;
            }
            if edge == ABE_TOP {
                query.rc.bottom = query.rc.top + height;
            } else {
                query.rc.top = query.rc.bottom - height;
            }
            let proposed = rect(query.rc);
            if proposed != self.rect {
                if SHAppBarMessage(ABM_SETPOS, &mut query) == 0 {
                    self.release();
                    return None;
                }
                self.rect = rect(query.rc);
            }
            Some(self.rect)
        }
    }
}
fn rect(r: RECT) -> Bounds {
    [r.left, r.top, r.right - r.left, r.bottom - r.top]
}
impl Drop for Band {
    fn drop(&mut self) {
        self.release();
    }
}

#[derive(PartialEq, Clone, Copy)]
struct Layout {
    screen: Bounds,
    status: i32,
    shelf: i32,
    native: i32,
    top: bool,
    auto: bool,
    replace: bool,
    live: bool,
}

impl Layout {
    fn requested(&self) -> i32 {
        if self.auto {
            0
        } else {
            (self.shelf - self.native).max(0)
        }
    }
    fn shelf_rect(&self, band: Option<Bounds>, status: Bounds) -> Bounds {
        let [_, _, width, height] = self.screen;
        let y = if self.top {
            status[1] + status[3]
        } else {
            height - self.shelf
        };
        let [x, approved, w, _] = band.unwrap_or([0, y, width, self.shelf]);
        [x, approved, w, self.shelf]
    }
}

#[derive(Default)]
pub struct Desktop {
    upper: Band,
    lower: Band,
    guard: Option<Guard>,
    last: Option<Layout>,
    tray_checked: Option<Instant>,
    pub bar: Bounds,
    pub status: Bounds,
    pub peek: Option<Instant>,
    pub failed: bool,
    dirty: bool,
    outside: Option<Instant>,
}
impl Desktop {
    pub fn invalidate(&mut self, restart: bool) {
        self.dirty = true;
        if restart {
            self.lower.release();
            self.upper.release();
        }
    }
    pub fn peek(&mut self) {
        self.peek = Some(Instant::now() + Duration::from_secs(10));
        if let Some(g) = &mut self.guard {
            g.pulse(true);
        }
    }
    pub fn arrange(&mut self, o: &Options, dock: HWND, upper: HWND, live: bool) {
        let dpi = unsafe { GetDpiForSystem() } as i32;
        let px = |dip: i32| (dip * dpi + 48) / 96;
        let screen = unsafe {
            [
                0,
                0,
                GetSystemMetrics(SM_CXSCREEN),
                GetSystemMetrics(SM_CYSCREEN),
            ]
        };
        if self.peek.is_some_and(|end| Instant::now() >= end) {
            self.peek = None;
        }
        let replace = o.replace && live && !self.failed;
        if !replace {
            self.guard = None;
            if !o.replace {
                self.failed = false;
            }
        }
        // Explorer generally keeps its original work-area reservation while its
        // window is hidden. Claim only the remaining height on the same edge.
        let top = o.top && !o.status;
        let edge = if top { ABE_TOP } else { ABE_BOTTOM };
        let cached = self.last.filter(|p| {
            p.screen == screen
                && p.replace
                && p.top == top
                && !self.dirty
                && self
                    .tray_checked
                    .is_some_and(|t| t.elapsed() < Duration::from_secs(5))
        });
        let mut native = 0;
        if let Some(layout) = cached.filter(|_| replace) {
            native = layout.native;
        } else if replace {
            self.tray_checked = Some(Instant::now());
            let mut tray = data(guard::tray());
            unsafe {
                if SHAppBarMessage(ABM_GETTASKBARPOS, &mut tray) != 0
                    && tray.uEdge == edge
                    && SHAppBarMessage(ABM_GETSTATE, &mut data(null_mut())) & ABS_AUTOHIDE as usize
                        == 0
                {
                    native = (tray.rc.bottom - tray.rc.top).clamp(0, px(120));
                }
            }
        }
        let plan = Layout {
            screen,
            status: if o.status { px(36) } else { 0 },
            shelf: px([56, 64, 76][o.size]).max(native),
            native,
            top,
            auto: o.autohide,
            replace,
            live,
        };
        if self.dirty || self.last != Some(plan) {
            self.last = Some(plan);
            self.dirty = false;
            self.status = [0, 0, screen[2], plan.status];
            let mut band = None;
            if live {
                if let Some(approved) = self.upper.reserve(upper, ABE_TOP, plan.status, screen) {
                    self.status = approved;
                }
                band = self.lower.reserve(dock, edge, plan.requested(), screen);
                if plan.requested() > 0 && band.is_none() {
                    self.failed = true;
                }
            }
            self.bar = plan.shelf_rect(band, self.status);
            if !replace && live && plan.auto && !top {
                self.bar[1] = crate::shell::work()[3] - plan.shelf;
            }
        }
        if replace && !self.failed {
            if self.guard.is_none() {
                self.guard = Guard::start(false).ok();
            }
            if !self
                .guard
                .as_mut()
                .is_some_and(|g| g.pulse(self.peek.is_some()))
            {
                self.failed = true;
                self.guard = None;
            }
        }
        if self.failed {
            self.guard = None;
        }
    }

    pub fn collapsed(&mut self, auto: bool, top: bool) -> bool {
        if !auto {
            self.outside = None;
            return false;
        }
        let mut cursor = POINT::default();
        unsafe {
            GetCursorPos(&mut cursor);
        }
        let [x, y, w, h] = self.bar;
        let inside = cursor.x >= x && cursor.x < x + w && cursor.y >= y && cursor.y < y + h;
        let edge = if top {
            cursor.y <= y + 3
        } else {
            cursor.y >= y + h - 4
        };
        if inside && (self.outside.is_none() || edge) {
            self.outside = None;
        } else if !inside {
            self.outside.get_or_insert_with(Instant::now);
        }
        self.outside
            .is_some_and(|t| t.elapsed() > Duration::from_millis(700))
    }
}

#[test]
fn residual_band_avoids_reserving_windows_height_twice() {
    let mut l = Layout {
        screen: [0, 0, 1920, 1080],
        status: 36,
        shelf: 64,
        native: 48,
        top: false,
        auto: false,
        replace: true,
        live: true,
    };
    assert_eq!(l.requested(), 16);
    assert_eq!(
        l.shelf_rect(Some([0, 1016, 1920, 16]), [0, 0, 1920, 36]),
        [0, 1016, 1920, 64]
    );
    l.native = 0;
    assert_eq!(l.requested(), 64);
    l.auto = true;
    assert_eq!(l.requested(), 0);
}
