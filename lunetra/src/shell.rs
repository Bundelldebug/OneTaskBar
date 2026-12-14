use std::{
    ffi::{OsStr, OsString},
    mem::size_of,
    os::windows::ffi::{OsStrExt, OsStringExt},
    path::{Path, PathBuf},
    ptr::{null, null_mut},
};
use windows_sys::Win32::{
    Foundation::*,
    Graphics::{Dwm::*, Gdi::*},
    System::{Registry::*, Threading::*},
    UI::{Controls::Dialogs::*, Shell::ShellExecuteW, WindowsAndMessaging::*},
};

pub fn wide(s: impl AsRef<OsStr>) -> Vec<u16> {
    s.as_ref().encode_wide().chain([0]).collect()
}

pub fn work() -> [i32; 4] {
    let mut r = RECT::default();
    unsafe {
        if SystemParametersInfoW(SPI_GETWORKAREA, 0, (&raw mut r).cast(), 0) == 0 {
            r.right = GetSystemMetrics(SM_CXSCREEN);
            r.bottom = GetSystemMetrics(SM_CYSCREEN);
        }
    }
    [r.left, r.top, r.right, r.bottom]
}

pub fn is_fullscreen(hwnd: HWND) -> bool {
    unsafe {
        if hwnd.is_null()
            || hwnd == GetShellWindow()
            || hwnd == GetDesktopWindow()
            || IsIconic(hwnd) != 0
        {
            return false;
        }
        let mut name = [0; 72];
        let len = GetClassNameW(hwnd, name.as_mut_ptr(), name.len() as i32);
        let class = &name[..len as usize];
        if [
            "WorkerW",
            "Progman",
            "Shell_TrayWnd",
            "Shell_SecondaryTrayWnd",
            "Windows.UI.Core.CoreWindow",
        ]
        .iter()
        .any(|n| n.encode_utf16().eq(class.iter().copied()))
        {
            return false;
        }
        let mut r = RECT::default();
        if GetClientRect(hwnd, &mut r) == 0 {
            return false;
        }
        let mut point = POINT::default();
        if ClientToScreen(hwnd, &mut point) == 0 {
            return false;
        }
        point.x <= 0
            && point.y <= 0
            && r.right + point.x >= GetSystemMetrics(SM_CXSCREEN)
            && r.bottom + point.y >= GetSystemMetrics(SM_CYSCREEN)
    }
}

pub fn system_dark() -> bool {
    let mut light = 1u32;
    let mut len = 4;
    unsafe {
        RegGetValueW(
            HKEY_CURRENT_USER,
            windows_sys::w!("Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
            windows_sys::w!("AppsUseLightTheme"),
            RRF_RT_REG_DWORD,
            null_mut(),
            (&raw mut light).cast(),
            &mut len,
        );
    }
    light == 0
}

pub fn reduced_motion() -> bool {
    let mut enabled = 1i32;
    unsafe {
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, (&raw mut enabled).cast(), 0);
    }
    enabled == 0
}

pub struct Task {
    pub id: isize,
    pub pid: u32,
    pub title: String,
    pub path: Option<PathBuf>,
    seen: bool,
}

struct Scan<'a> {
    tasks: &'a mut Vec<Task>,
    changed: bool,
}

impl Scan<'_> {
    fn observe(&mut self, id: isize, pid: u32, title: &[u16]) {
        if let Some(task) = self.tasks.iter_mut().find(|t| t.id == id && t.pid == pid) {
            task.seen = true;
            if !task.title.encode_utf16().eq(title.iter().copied()) {
                task.title = String::from_utf16_lossy(title);
                self.changed = true;
            }
        } else {
            self.tasks.push(Task {
                id,
                pid,
                title: String::from_utf16_lossy(title),
                path: process_path(pid),
                seen: true,
            });
            self.changed = true;
        }
    }

    fn finish(self) -> bool {
        let count = self.tasks.len();
        self.tasks.retain_mut(|task| std::mem::take(&mut task.seen));
        self.changed || count != self.tasks.len()
    }
}

pub fn process_path(pid: u32) -> Option<PathBuf> {
    unsafe {
        let proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
        if proc.is_null() {
            return None;
        }
        let mut buf = [0u16; 1024];
        let mut len = buf.len() as u32;
        let ok = QueryFullProcessImageNameW(proc, 0, buf.as_mut_ptr(), &mut len);
        CloseHandle(proc);
        (ok != 0).then(|| PathBuf::from(OsString::from_wide(&buf[..len as usize])))
    }
}

unsafe extern "system" fn collect(hwnd: HWND, arg: LPARAM) -> i32 {
    unsafe {
        let mut pid = 0;
        GetWindowThreadProcessId(hwnd, &mut pid);
        if pid == GetCurrentProcessId() || hwnd == GetShellWindow() || IsWindowVisible(hwnd) == 0 {
            return 1;
        }
        let style = GetWindowLongW(hwnd, GWL_EXSTYLE) as u32;
        if style & WS_EX_APPWINDOW == 0
            && (style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) != 0
                || !GetWindow(hwnd, GW_OWNER).is_null())
        {
            return 1;
        }
        let mut buf = [0u16; 512];
        let len = GetWindowTextW(hwnd, buf.as_mut_ptr(), buf.len() as i32);
        if len <= 0 {
            return 1;
        }
        let mut hidden = 0u32;
        DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED as u32, (&raw mut hidden).cast(), 4);
        if hidden != 0 {
            return 1;
        }
        let scan = &mut *(arg as *mut Scan<'_>);
        scan.observe(hwnd as isize, pid, &buf[..len as usize]);
        1
    }
}

pub fn refresh_tasks(tasks: &mut Vec<Task>) -> bool {
    // Retain slot order, executable paths and unchanged titles across Z-order changes.
    let mut scan = Scan {
        tasks,
        changed: false,
    };
    unsafe {
        EnumWindows(Some(collect), (&raw mut scan) as isize);
    }
    scan.finish()
}

#[test]
fn unchanged_tasks_keep_slots_and_title_storage() {
    let mut tasks = Vec::new();
    let mut scan = Scan {
        tasks: &mut tasks,
        changed: false,
    };
    scan.observe(1, 0, &[65]);
    scan.observe(2, 0, &[66]);
    assert!(scan.finish());
    let original = tasks[0].title.as_ptr();
    let mut scan = Scan {
        tasks: &mut tasks,
        changed: false,
    };
    scan.observe(2, 0, &[66]);
    scan.observe(1, 0, &[65]);
    assert!(!scan.finish());
    assert_eq!(original, tasks[0].title.as_ptr());
    let mut scan = Scan {
        tasks: &mut tasks,
        changed: false,
    };
    scan.observe(2, 0, &[67]);
    assert!(scan.finish());
    assert_eq!(tasks.len(), 1);
    assert_eq!(tasks[0].title, "C");
}

impl Task {
    pub fn activate(&self, minimize: bool) -> anyhow::Result<()> {
        unsafe {
            let hwnd = self.id as HWND;
            let mut pid = 0;
            GetWindowThreadProcessId(hwnd, &mut pid);
            anyhow::ensure!(
                pid == self.pid && IsWindowVisible(hwnd) != 0,
                "창이 이미 닫혔습니다."
            );
            if IsIconic(hwnd) != 0 {
                ShowWindowAsync(hwnd, SW_RESTORE);
            } else if minimize {
                ShowWindowAsync(hwnd, SW_MINIMIZE);
                return Ok(());
            }
            anyhow::ensure!(
                SetForegroundWindow(hwnd) != 0,
                "Windows에서 창 전환을 허용하지 않았습니다."
            );
            Ok(())
        }
    }
}

pub fn launch(path: &Path) -> anyhow::Result<()> {
    let ok = unsafe {
        ShellExecuteW(
            null_mut(),
            wide("open").as_ptr(),
            wide(path).as_ptr(),
            null(),
            null(),
            SW_SHOWNORMAL,
        )
    };
    anyhow::ensure!(
        ok as usize > 32,
        "앱을 열 수 없습니다. 파일 위치와 권한을 확인하세요."
    );
    Ok(())
}

pub fn choose(owner: HWND) -> Option<PathBuf> {
    let mut buf = [0u16; 32768];
    let filter = wide("앱 및 바로 가기 (*.exe, *.lnk)\0*.exe;*.lnk\0");
    let mut dialog = OPENFILENAMEW {
        lStructSize: size_of::<OPENFILENAMEW>() as u32,
        hwndOwner: owner,
        lpstrFilter: filter.as_ptr(),
        lpstrFile: buf.as_mut_ptr(),
        nMaxFile: buf.len() as u32,
        Flags: OFN_FILEMUSTEXIST
            | OFN_PATHMUSTEXIST
            | OFN_NOCHANGEDIR
            | OFN_DONTADDTORECENT
            | OFN_NODEREFERENCELINKS,
        ..Default::default()
    };
    if unsafe { GetOpenFileNameW(&mut dialog) } == 0 {
        return None;
    }
    Some(OsString::from_wide(&buf[..buf.iter().position(|v| *v == 0)?]).into())
}

pub fn shortcuts() -> Vec<PathBuf> {
    fn visit(dir: &Path, paths: &mut Vec<PathBuf>, depth: u8) {
        if depth == 0 {
            return;
        }
        let Ok(entries) = dir.read_dir() else {
            return;
        };
        for item in entries.flatten() {
            let path = item.path();
            if item.file_type().is_ok_and(|t| t.is_dir()) {
                visit(&path, paths, depth - 1);
            } else if path
                .extension()
                .is_some_and(|s| s.eq_ignore_ascii_case("lnk"))
            {
                paths.push(path);
            }
        }
    }
    let mut paths = vec![];
    for key in ["APPDATA", "PROGRAMDATA"] {
        if let Some(root) = std::env::var_os(key) {
            visit(
                &PathBuf::from(root).join(r"Microsoft\Windows\Start Menu\Programs"),
                &mut paths,
                6,
            );
        }
    }
    paths.sort_by_cached_key(|p| label(p).to_lowercase());
    paths
}

pub fn recent() -> Vec<PathBuf> {
    let Some(root) = std::env::var_os("APPDATA") else {
        return vec![];
    };
    let Ok(entries) = PathBuf::from(root)
        .join(r"Microsoft\Windows\Recent")
        .read_dir()
    else {
        return vec![];
    };
    let mut paths: Vec<_> = entries
        .flatten()
        .filter_map(|entry| {
            let path = entry.path();
            if !path.extension()?.eq_ignore_ascii_case("lnk") {
                return None;
            }
            Some((entry.metadata().ok()?.modified().ok()?, path))
        })
        .collect();
    paths.sort_unstable_by_key(|v| std::cmp::Reverse(v.0));
    paths.into_iter().take(12).map(|v| v.1).collect()
}

pub fn label(path: &Path) -> String {
    path.file_stem()
        .unwrap_or_default()
        .to_string_lossy()
        .into_owned()
}
