use crate::shell::Task;
use std::ptr::null_mut;
use windows_sys::{
    Win32::{
        Foundation::*,
        Graphics::Dwm::*,
        UI::{HiDpi::GetDpiForSystem, WindowsAndMessaging::*},
    },
    w,
};

pub struct Preview {
    window: HWND,
    thumbnail: isize,
}
impl Drop for Preview {
    fn drop(&mut self) {
        unsafe {
            if self.thumbnail != 0 {
                DwmUnregisterThumbnail(self.thumbnail);
            }
            DestroyWindow(self.window);
        }
    }
}

impl Preview {
    pub fn show(task: &Task, bar: [i32; 4], top: bool) -> Option<Self> {
        unsafe {
            let source = task.id as HWND;
            let mut pid = 0;
            GetWindowThreadProcessId(source, &mut pid);
            if pid != task.pid || IsWindowVisible(source) == 0 {
                return None;
            }
            let window = CreateWindowExW(
                WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_TRANSPARENT,
                w!("STATIC"),
                null_mut(),
                WS_POPUP,
                0,
                0,
                1,
                1,
                null_mut(),
                null_mut(),
                null_mut(),
                null_mut(),
            );
            if window.is_null() {
                return None;
            }
            let mut preview = Self {
                window,
                thumbnail: 0,
            };
            if DwmRegisterThumbnail(window, source, &mut preview.thumbnail) < 0 {
                return None;
            }
            let mut size = SIZE::default();
            if DwmQueryThumbnailSourceSize(preview.thumbnail, &mut size) < 0
                || size.cx <= 0
                || size.cy <= 0
            {
                return None;
            }
            let dpi = GetDpiForSystem() as f64 / 96.;
            let ratio = (300. * dpi / size.cx as f64)
                .min(188. * dpi / size.cy as f64)
                .min(1.);
            let width = (size.cx as f64 * ratio).round() as i32;
            let height = (size.cy as f64 * ratio).round() as i32;
            let props = DWM_THUMBNAIL_PROPERTIES {
                dwFlags: DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY,
                rcDestination: RECT {
                    left: 0,
                    top: 0,
                    right: width,
                    bottom: height,
                },
                opacity: 255,
                fVisible: 1,
                ..Default::default()
            };
            if DwmUpdateThumbnailProperties(preview.thumbnail, &props) < 0 {
                return None;
            }
            let corners = 2u32;
            DwmSetWindowAttribute(
                window,
                DWMWA_WINDOW_CORNER_PREFERENCE as u32,
                (&raw const corners).cast(),
                4,
            );
            let mut p = POINT::default();
            GetCursorPos(&mut p);
            let x = (p.x - width / 2).clamp(0, (GetSystemMetrics(SM_CXSCREEN) - width).max(0));
            let gap = (10. * dpi) as i32;
            let y = if top {
                bar[1] + bar[3] + gap
            } else {
                bar[1] - height - gap
            };
            SetWindowPos(
                window,
                HWND_TOPMOST,
                x,
                y,
                width,
                height,
                SWP_NOACTIVATE | SWP_SHOWWINDOW,
            );
            Some(preview)
        }
    }
}
