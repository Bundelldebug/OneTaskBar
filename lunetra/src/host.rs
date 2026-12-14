use crate::{edges::*, motion::Travel};
use std::sync::OnceLock;
static TASKBAR_CREATED: OnceLock<u32> = OnceLock::new();
#[derive(Copy, Clone, Debug, PartialEq)]
pub enum Role {
    Panel,
    Dock,
    Status,
    Popup,
}
pub type Channel = Sender<(Role, String)>;
impl Role {
    pub fn name(self) -> &'static str {
        match self {
            Self::Panel => "panel",
            Self::Dock => "dock",
            Self::Status => "status",
            Self::Popup => "popup",
        }
    }
}
use crate::shell::{wide, work};
use anyhow::{Result, ensure};
use base64::{Engine, engine::general_purpose::STANDARD};
use raw_window_handle::{HandleError, HasWindowHandle, Win32WindowHandle, WindowHandle};
use std::{num::NonZeroIsize, path::PathBuf, ptr::null_mut, sync::mpsc::Sender};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::Dwm::*,
    System::LibraryLoader::GetModuleHandleW,
    UI::{HiDpi::*, WindowsAndMessaging::*},
};
use wry::{WebContext, WebView, WebViewBuilder, WebViewBuilderExtWindows};

pub const REOPEN: u32 = WM_APP + 2;
pub const WAKE: u32 = WM_APP + 3;
pub const DOCK: &str = "Lunetra.Bar";
pub const DISMISS: u32 = WM_APP + 13;

unsafe extern "system" fn proc(hwnd: HWND, msg: u32, w: WPARAM, l: LPARAM) -> LRESULT {
    unsafe {
        if Some(&msg) == TASKBAR_CREATED.get() {
            PostMessageW(hwnd, RESTART, 0, 0);
        }
        match msg {
            NOTIFY if w == 1 => {
                PostMessageW(hwnd, REFLOW, 0, 0);
                0
            }
            WM_DISPLAYCHANGE => {
                PostMessageW(hwnd, REFLOW, 0, 0);
                DefWindowProcW(hwnd, msg, w, l)
            }
            WM_ACTIVATE if w & 0xffff == WA_INACTIVE as usize => {
                PostMessageW(hwnd, DISMISS, 0, 0);
                DefWindowProcW(hwnd, msg, w, l)
            }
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
    pub last_cover: std::cell::RefCell<Option<std::sync::Arc<str>>>,
    bounds: [i32; 4],
    travel: Option<Travel>,
}

fn document(role: Role, verify: bool) -> String {
    include_str!("../ui/index.html")
        .replace(
            "/*STYLE*/",
            concat!(
                include_str!("../ui/style.css"),
                "\n",
                include_str!("../ui/desktop.css"),
                "\n",
                include_str!("../ui/widgets.css"),
                "\n",
                include_str!("../ui/controls.css"),
                "\n",
                include_str!("../ui/shell.css"),
                "\n",
                include_str!("../ui/player.css")
            ),
        )
        .replace(
            "__ROBOTO__",
            &STANDARD.encode(include_bytes!("../assets/roboto.woff2")),
        )
        .replace(
            "__SYMBOLS__",
            &STANDARD.encode(include_bytes!("../assets/symbols.woff2")),
        )
        .replace(
            "/*SCRIPT*/",
            concat!(
                include_str!("../ui/widgets.js"),
                "\n",
                include_str!("../ui/desktop.js"),
                "\n",
                include_str!("../ui/controls.js"),
                "\n",
                include_str!("../ui/motion.js"),
                "\n",
                include_str!("../ui/player.js"),
                "\n",
                include_str!("../ui/wireless.js"),
                "\n",
                include_str!("../ui/app.js")
            ),
        )
        .replace("__MODE__", role.name())
        .replace("__VERIFY__", if verify { "yes" } else { "no" })
        .replace("__VERSION__", env!("CARGO_PKG_VERSION"))
}

impl Surface {
    pub fn new(role: Role, dir: PathBuf, tx: Channel, verify: bool) -> Result<Self> {
        let dock = matches!(role, Role::Dock | Role::Status);
        let name = if role == Role::Dock {
            DOCK.to_owned()
        } else {
            format!("Lunetra.{}", role.name())
        };
        let class = wide(if verify {
            format!("{name}.Check")
        } else {
            name
        });
        TASKBAR_CREATED
            .get_or_init(|| unsafe { RegisterWindowMessageW(windows_sys::w!("TaskbarCreated")) });
        let native = unsafe {
            let instance = GetModuleHandleW(null_mut());
            RegisterClassW(&WNDCLASSW {
                lpfnWndProc: Some(proc),
                hInstance: instance,
                lpszClassName: class.as_ptr(),
                // MAKEINTRESOURCEW(1) is the numeric icon ID in lunetra.rc.
                hIcon: LoadIconW(instance, std::ptr::without_provenance(1)),
                hCursor: LoadCursorW(null_mut(), IDC_ARROW),
                ..Default::default()
            });
            let [x, y, right, bottom] = work();
            let dpi = GetDpiForSystem() as i32;
            let (width, height) = match role {
                Role::Dock => (right - x, 64 * dpi / 96),
                Role::Status => (right - x, 36 * dpi / 96),
                Role::Popup => (414 * dpi / 96, 566 * dpi / 96),
                Role::Panel => (
                    (1040 * dpi / 96).min(right - x - 32),
                    (800 * dpi / 96).min(bottom - y - 32),
                ),
            };
            let (ex, style) = if dock {
                (
                    WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                    WS_POPUP,
                )
            } else {
                if role == Role::Popup {
                    (WS_EX_TOOLWINDOW | WS_EX_TOPMOST, WS_POPUP)
                } else {
                    (WS_EX_APPWINDOW, WS_OVERLAPPEDWINDOW)
                }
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
            // Let DWM composite WebView2's alpha coverage at the outer corners.
            // A binary HWND region would turn fractional edges into stair steps.
            if role != Role::Panel {
                use windows_sys::Win32::Graphics::Gdi::{CreateRectRgn, DeleteObject};
                let region = CreateRectRgn(0, 0, -1, -1);
                if !region.is_null() {
                    let blur = DWM_BLURBEHIND {
                        dwFlags: DWM_BB_ENABLE | DWM_BB_BLURREGION,
                        fEnable: 1,
                        hRgnBlur: region,
                        ..Default::default()
                    };
                    DwmEnableBlurBehindWindow(hwnd, &blur);
                    DeleteObject(region);
                }
            }
            let corners: u32 = if role == Role::Panel { 2 } else { 1 };
            DwmSetWindowAttribute(
                hwnd,
                DWMWA_WINDOW_CORNER_PREFERENCE as u32,
                (&raw const corners).cast(),
                4,
            );
            Native(hwnd)
        };
        let mut ctx = WebContext::new(Some(dir.canonicalize()?.join("WebView")));
        let initial = std::cell::Cell::new(true);
        let handle = native.0 as isize;
        let view = WebViewBuilder::with_web_context(&mut ctx)
            .with_transparent(role != Role::Panel)
            .with_html(document(role, verify))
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
                let _ = tx.send((role, req.into_body()));
                unsafe {
                    PostMessageW(handle as HWND, WAKE, 0, 0);
                }
            })
            .build(&native)?;
        Ok(Self {
            native,
            view,
            ready: false,
            last_cover: Default::default(),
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
        }
    }

    pub fn animate(&mut self) {
        let Some(travel) = self.travel.as_ref() else {
            return;
        };
        let ([x, y], done) = travel.frame(self.bounds);
        let [left, top, right, bottom] = unsafe {
            [
                0,
                0,
                GetSystemMetrics(SM_CXSCREEN),
                GetSystemMetrics(SM_CYSCREEN),
            ]
        };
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

    pub fn visible(&self, show: bool) {
        unsafe {
            if (IsWindowVisible(self.hwnd()) != 0) != show {
                ShowWindow(self.hwnd(), if show { SW_SHOWNOACTIVATE } else { SW_HIDE });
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
