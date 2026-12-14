use crate::motion::Travel;
use crate::shell::{wide, work};
use anyhow::{Result, ensure};
use base64::{Engine, engine::general_purpose::STANDARD};
use raw_window_handle::{HandleError, HasWindowHandle, Win32WindowHandle, WindowHandle};
use std::{num::NonZeroIsize, path::PathBuf, ptr::null_mut, sync::mpsc::Sender};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Gdi::*,
    System::LibraryLoader::GetModuleHandleW,
    UI::{HiDpi::*, WindowsAndMessaging::*},
};
use wry::{WebContext, WebView, WebViewBuilder, WebViewBuilderExtWindows};

pub const REOPEN: u32 = WM_APP + 2;
pub const WAKE: u32 = WM_APP + 3;
pub const DOCK: &str = "Lunetra.Bar";
const PANEL: &str = "Lunetra.Panel";

unsafe extern "system" fn proc(hwnd: HWND, msg: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    unsafe {
        match msg {
            WM_CLOSE => {
                ShowWindow(hwnd, SW_HIDE);
                PostMessageW(hwnd, WAKE, 1, 0);
                0
            }
            WM_DPICHANGED => {
                let r = &*(l as *const RECT);
                SetWindowPos(
                    hwnd,
                    null_mut(),
                    r.left,
                    r.top,
                    r.right - r.left,
                    r.bottom - r.top,
                    SWP_NOACTIVATE | SWP_NOZORDER,
                );
                0
            }
            WM_GETMINMAXINFO if GetWindowLongW(hwnd, GWL_STYLE) as u32 & WS_POPUP == 0 => {
                let dpi = GetDpiForWindow(hwnd) as i32;
                (*(l as *mut MINMAXINFO)).ptMinTrackSize = POINT {
                    x: 460 * dpi / 96,
                    y: 400 * dpi / 96,
                };
                0
            }
            _ => DefWindowProcW(hwnd, msg, w, l),
        }
    }
}

struct Native(HWND);
impl HasWindowHandle for Native {
    fn window_handle(&self) -> Result<WindowHandle<'_>, HandleError> {
        let raw = Win32WindowHandle::new(
            NonZeroIsize::new(self.0 as isize).ok_or(HandleError::Unavailable)?,
        );
        // Owned by this thread until the WebView has been released.
        Ok(unsafe { WindowHandle::borrow_raw(raw.into()) })
    }
}
impl Drop for Native {
    fn drop(&mut self) {
        unsafe {
            DestroyWindow(self.0);
        }
    }
}

pub struct Surface {
    pub view: WebView,
    native: Native,
    pub ready: bool,
    bounds: [i32; 4],
    travel: Option<Travel>,
}

fn document(dock: bool, verify: bool) -> String {
    include_str!("../ui/index.html")
        .replace("/*STYLE*/", include_str!("../ui/style.css"))
        .replace(
            "__ROBOTO__",
            &STANDARD.encode(include_bytes!("../assets/roboto.woff2")),
        )
        .replace(
            "__SYMBOLS__",
            &STANDARD.encode(include_bytes!("../assets/symbols.woff2")),
        )
        .replace("/*SCRIPT*/", include_str!("../ui/app.js"))
        .replace("__MODE__", if dock { "dock" } else { "panel" })
        .replace("__VERIFY__", if verify { "yes" } else { "no" })
        .replace("__VERSION__", env!("CARGO_PKG_VERSION"))
}

impl Surface {
    pub fn new(dock: bool, dir: PathBuf, tx: Sender<(bool, String)>, verify: bool) -> Result<Self> {
        let class = wide(match (dock, verify) {
            (true, false) => DOCK,
            (false, false) => PANEL,
            (true, true) => "Lunetra.CheckBar",
            _ => "Lunetra.CheckPanel",
        });
        let native = unsafe {
            let instance = GetModuleHandleW(null_mut());
            RegisterClassW(&WNDCLASSW {
                lpfnWndProc: Some(proc),
                hInstance: instance,
                lpszClassName: class.as_ptr(),
                hIcon: LoadIconW(instance, 1 as *const u16),
                hCursor: LoadCursorW(null_mut(), IDC_ARROW),
                ..Default::default()
            });
            let [x, y, right, bottom] = work();
            let dpi = GetDpiForSystem() as i32;
            let width = (1040 * dpi / 96).min(right - x - 32);
            let height = (800 * dpi / 96).min(bottom - y - 32);
            let (ex, style) = if dock {
                (
                    WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                    WS_POPUP,
                )
            } else {
                (WS_EX_APPWINDOW, WS_OVERLAPPEDWINDOW)
            };
            let hwnd = CreateWindowExW(
                ex,
                class.as_ptr(),
                wide("Lunetra").as_ptr(),
                style | WS_CLIPCHILDREN,
                (x + right - width) / 2,
                (y + bottom - height) / 2,
                width,
                height,
                null_mut(),
                null_mut(),
                instance,
                null_mut(),
            );
            ensure!(!hwnd.is_null(), "창을 만들 수 없습니다.");
            Native(hwnd)
        };
        let mut ctx = WebContext::new(Some(dir.canonicalize()?.join("WebView")));
        let initial = std::cell::Cell::new(true);
        let handle = native.0 as isize;
        let view = WebViewBuilder::with_web_context(&mut ctx)
            .with_html(document(dock, verify))
            // NavigateToString delivers the embedded document as a data URI.
            .with_navigation_handler(move |url| {
                initial.replace(false)
                    && (url == "about:blank"
                        || url.starts_with("data:text/html;charset=utf-8;base64,"))
            })
            .with_new_window_req_handler(|_| false)
            .with_browser_accelerator_keys(false)
            .with_hotkeys_zoom(false)
            .with_devtools(false)
            .with_focused(false)
            .with_ipc_handler(move |req| {
                let _ = tx.send((dock, req.into_body()));
                unsafe {
                    PostMessageW(handle as HWND, WAKE, 0, 0);
                }
            })
            .build(&native)?;
        Ok(Self {
            native,
            view,
            ready: false,
            bounds: [0; 4],
            travel: None,
        })
    }

    pub fn hwnd(&self) -> HWND {
        self.native.0
    }

    pub fn position(&mut self, bounds: [i32; 4], animate: bool) {
        if bounds == self.bounds && (animate || self.travel.is_none()) {
            return;
        }
        let old = self.bounds;
        self.bounds = bounds;
        let [x, y, w, h] = bounds;
        unsafe {
            if animate
                && old[2..] == bounds[2..]
                && IsWindowVisible(self.hwnd()) != 0
                && SetTimer(self.hwnd(), 2, 16, None) != 0
            {
                self.travel = Some(Travel::retarget(self.travel.as_ref(), old, bounds));
                return;
            }
            if self.travel.take().is_some() {
                KillTimer(self.hwnd(), 2);
            }
            SetWindowPos(self.hwnd(), HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
            let region = CreateRoundRectRgn(0, 0, w + 1, h + 1, h, h);
            if SetWindowRgn(self.hwnd(), region, 1) == 0 {
                DeleteObject(region);
            }
        }
    }

    pub fn animate(&mut self) {
        let Some(travel) = self.travel.as_ref() else {
            return;
        };
        let ([x, y], done) = travel.frame(self.bounds);
        let [left, top, right, bottom] = work();
        let x = x.clamp(left, (right - self.bounds[2]).max(left));
        let y = y.clamp(top, (bottom - self.bounds[3]).max(top));
        unsafe {
            SetWindowPos(
                self.hwnd(),
                null_mut(),
                x,
                y,
                0,
                0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE,
            );
            if done {
                KillTimer(self.hwnd(), 2);
                self.travel = None;
            }
        }
    }

    pub fn show_panel(&self) {
        unsafe {
            ShowWindow(
                self.hwnd(),
                if IsIconic(self.hwnd()) != 0 {
                    SW_RESTORE
                } else {
                    SW_SHOW
                },
            );
            SetForegroundWindow(self.hwnd());
        }
        let _ = self.view.focus();
    }
}
