use crate::{
    host::*,
    icons::Icons,
    model::*,
    shell::{self, Task},
};
use anyhow::{Result, bail, ensure};
use serde_json::{Value, json};
use std::ptr::null_mut;
use std::{
    path::{Path, PathBuf},
    sync::mpsc::{self, Sender},
    time::{Duration, Instant},
};
use windows_sys::Win32::UI::{HiDpi::*, WindowsAndMessaging::*};

struct Session {
    profile: Profile,
    dir: PathBuf,
    dock: Surface,
    panel: Option<Surface>,
    page: String,
    tx: Sender<(bool, String)>,
    icons: Icons,
    tasks: Vec<Task>,
    links: Vec<PathBuf>,
    active: isize,
    slots: usize,
    dark: bool,
    reduced: bool,
    verify: bool,
    checked: [bool; 2],
}

fn item(path: &Path, icons: &mut Icons) -> Value {
    json!({"name":shell::label(path),"icon":icons.get(path)})
}

impl Session {
    fn open(&mut self, page: &str) -> Result<()> {
        self.page = page.to_owned();
        if self.panel.is_none() {
            self.panel = Some(Surface::new(
                false,
                self.dir.clone(),
                self.tx.clone(),
                self.verify,
            )?);
        }
        let panel = self.panel.as_ref().unwrap();
        if panel.ready {
            panel.show_panel();
            panel
                .view
                .evaluate_script(&format!("go({})", json!(page)))?;
        }
        Ok(())
    }

    fn refresh(&mut self, force: bool) -> Result<()> {
        let foreground = unsafe { GetForegroundWindow() };
        let own = foreground == self.dock.hwnd()
            || self.panel.as_ref().is_some_and(|p| p.hwnd() == foreground);
        let active = if own {
            self.active
        } else {
            foreground as isize
        };
        let tasks_changed = !self.verify && shell::refresh_tasks(&mut self.tasks);
        let dark = shell::system_dark();
        let reduced = shell::reduced_motion();
        let opts = &self.profile.options;
        let hide = opts.fullscreen && !own && shell::is_fullscreen(foreground);
        let changed = force
            || tasks_changed
            || active != self.active
            || dark != self.dark
            || reduced != self.reduced;
        self.active = active;
        self.dark = dark;
        self.reduced = reduced;
        if !changed {
            self.place(hide);
            return Ok(());
        }
        let mut matched = vec![false; self.tasks.len()];
        let pinned: Vec<_> = self
            .profile
            .pins
            .iter()
            .map(|path| {
                let index = self.tasks.iter().position(|t| {
                    t.path
                        .as_ref()
                        .is_some_and(|p| p.as_os_str().eq_ignore_ascii_case(path.as_os_str()))
                });
                if let Some(i) = index {
                    matched[i] = true;
                }
                index
            })
            .collect();
        self.slots = pinned.len()
            + if opts.running {
                matched.iter().filter(|m| !**m).count()
            } else {
                0
            };
        self.place(hide);
        let opts = &self.profile.options;
        self.icons.retain(
            self.profile
                .pins
                .iter()
                .chain(self.tasks.iter().filter_map(|t| t.path.as_ref()))
                .collect(),
        );
        let pins: Vec<_> = self
            .profile
            .pins
            .iter()
            .zip(pinned)
            .enumerate()
            .map(|(i, (path, task))| {
                let mut entry = item(path, &mut self.icons);
                entry["pin"] = json!(i);
                if let Some(t) = task {
                    entry["task"] = json!(self.tasks[t].id);
                    entry["active"] = json!(self.tasks[t].id == active);
                }
                entry
            })
            .collect();
        let running: Vec<_> = self
            .tasks
            .iter()
            .zip(matched)
            .map(|(t, pinned)| {
                json!({"name":t.title,"task":t.id,"active":t.id==active,"matched":pinned,
                "canPin":t.path.as_deref().is_some_and(supported),
                "icon":t.path.as_deref().map(|p|self.icons.get(p)).unwrap_or_default()})
            })
            .collect();
        let data =
            json!({"options":opts,"dark":dark,"reduced":reduced,"pins":pins,"running":running});
        if self.verify && self.dock.ready && self.panel.as_ref().is_some_and(|s| s.ready) {
            // The isolated fixture never enumerates the user's windows or shortcuts.
            std::fs::write(self.dir.join("fixture.json"), serde_json::to_vec(&data)?)?;
        }
        let script = format!("update({data})");
        for s in std::iter::once(&self.dock)
            .chain(self.panel.iter())
            .filter(|s| s.ready)
        {
            s.view.evaluate_script(&script)?;
        }
        Ok(())
    }

    fn place(&mut self, hide: bool) {
        let opts = &self.profile.options;
        self.dock.position(
            opts.bounds(shell::work(), unsafe { GetDpiForSystem() }, self.slots),
            !opts.reduce && !self.reduced && !hide,
        );
        if !self.verify && self.dock.ready {
            unsafe {
                if (IsWindowVisible(self.dock.hwnd()) != 0) == hide {
                    ShowWindow(
                        self.dock.hwnd(),
                        if hide { SW_HIDE } else { SW_SHOWNOACTIVATE },
                    );
                }
            }
        }
    }

    fn change(&mut self, next: Profile) -> Result<()> {
        next.save(&self.dir.join("profile.json"))
            .map_err(|_| anyhow::anyhow!("설정을 저장하지 못했습니다."))?;
        self.profile = next;
        self.refresh(true)
    }

    fn command(&mut self, dock: bool, body: &str) -> Result<bool> {
        let v: Value = serde_json::from_str(body)?;
        let action = v["action"].as_str().unwrap_or("");
        let n = v["id"].as_u64().map(|i| i as usize).unwrap_or(usize::MAX);
        if action == "ready" {
            if dock {
                self.dock.ready = true;
            } else if let Some(s) = &mut self.panel {
                s.ready = true;
                if !self.verify {
                    s.show_panel();
                }
                s.view
                    .evaluate_script(&format!("go({})", json!(self.page)))?;
            }
            self.refresh(true)?;
            return Ok(false);
        }
        if self.verify {
            if action == "checked" {
                ensure!(v["ok"] == true, "화면 검사 실패 {v}");
                self.checked[dock as usize] = true;
            }
            return Ok(self.checked == [true, true]);
        }
        if !dock && self.panel.is_none() {
            return Ok(false);
        }
        let mut next = self.profile.clone();
        match action {
            "open" => {
                let page = v["page"].as_str().unwrap_or("");
                ensure!(
                    matches!(page, "find" | "style" | "tools"),
                    "페이지를 찾을 수 없습니다."
                );
                self.open(page)?;
            }
            "settings" if !dock => {
                let opts: Options = serde_json::from_value(v["options"].clone())?;
                ensure!(opts.valid(), "잘못된 설정입니다.");
                next.options = opts;
                self.change(next)?;
            }
            "choose" if !dock => {
                if let Some(path) = shell::choose(self.panel.as_ref().unwrap().hwnd()) {
                    next.add(path)?;
                    self.change(next)?;
                }
            }
            "catalog" if !dock => {
                self.links = shell::shortcuts();
                let names: Vec<_> = self.links.iter().map(|p| shell::label(p)).collect();
                self.panel
                    .as_ref()
                    .unwrap()
                    .view
                    .evaluate_script(&format!("catalog({})", json!(names)))?;
            }
            "pinLink" | "link" if !dock => {
                let path = self
                    .links
                    .get(n)
                    .ok_or_else(|| anyhow::anyhow!("앱을 찾을 수 없습니다."))?;
                if action == "link" {
                    shell::launch(path)?;
                    self.panel = None;
                } else {
                    next.add(path.clone())?;
                    self.change(next)?;
                }
            }
            "task" | "pinTask" => {
                let t = self
                    .tasks
                    .iter()
                    .find(|t| t.id == n as isize)
                    .ok_or_else(|| anyhow::anyhow!("창이 이미 닫혔습니다."))?;
                if action == "task" {
                    let foreground = unsafe { GetForegroundWindow() };
                    let active = if foreground == self.dock.hwnd() {
                        self.active
                    } else {
                        foreground as isize
                    };
                    t.activate(dock && next.options.minimize && active == t.id)?;
                    if !dock {
                        self.panel = None;
                    }
                } else if !dock {
                    next.add(
                        t.path
                            .clone()
                            .ok_or_else(|| anyhow::anyhow!("이 창은 고정할 수 없습니다."))?,
                    )?;
                    self.change(next)?;
                }
            }
            "launch" | "remove" | "up" | "down" if n < next.pins.len() => {
                match action {
                    "launch" => {
                        shell::launch(&next.pins[n])?;
                        if !dock {
                            self.panel = None;
                        }
                        return Ok(false);
                    }
                    "remove" if !dock => {
                        next.pins.remove(n);
                    }
                    "up" if !dock && n > 0 => next.pins.swap(n, n - 1),
                    "down" if !dock && n + 1 < next.pins.len() => next.pins.swap(n, n + 1),
                    _ => return Ok(false),
                }
                self.change(next)?;
            }
            "system" if !dock => {
                let uri = match v["key"].as_str().unwrap_or("") {
                    "sound" => "ms-settings:sound",
                    "network" => "ms-settings:network-status",
                    "bluetooth" => "ms-settings:bluetooth",
                    "display" => "ms-settings:display",
                    "time" => "ms-settings:dateandtime",
                    "bar" => "ms-settings:taskbar",
                    _ => return Ok(false),
                };
                shell::launch(Path::new(uri))?;
            }
            "close" if !dock => self.panel = None,
            "exit" if !dock => return Ok(true),
            _ => {}
        }
        Ok(false)
    }
}

pub fn run(dir: PathBuf, verify: bool) -> Result<()> {
    std::fs::create_dir_all(&dir)?;
    let file = dir.join("profile.json");
    let first = !file.exists() || verify;
    let profile = if first {
        let mut p = Profile::default();
        let root =
            PathBuf::from(std::env::var_os("SystemRoot").unwrap_or_else(|| r"C:\Windows".into()));
        for path in [
            "explorer.exe",
            r"System32\notepad.exe",
            r"System32\calc.exe",
        ] {
            let path = root.join(path);
            if path.is_file() {
                p.add(path)?;
            }
        }
        if !verify {
            p.save(&file)?;
        }
        p
    } else {
        Profile::load(&file)?
    };
    let (tx, rx) = mpsc::channel();
    let dock = Surface::new(true, dir.clone(), tx.clone(), verify)?;
    let mut app = Session {
        dir,
        profile,
        dock,
        panel: None,
        page: "style".into(),
        tx,
        icons: Icons::default(),
        tasks: vec![],
        links: vec![],
        active: 0,
        slots: 0,
        dark: false,
        reduced: false,
        verify,
        checked: [false; 2],
    };
    if first {
        app.open("style")?;
    }
    let mut msg = MSG::default();
    let start = Instant::now();
    unsafe {
        ensure!(SetTimer(app.dock.hwnd(), 1, 750, None) != 0, "타이머 오류");
    }
    loop {
        if verify && start.elapsed() > Duration::from_secs(18) {
            bail!(
                "WebView 검사 시간 초과 {:?}, ready {} {:?}",
                app.checked,
                app.dock.ready,
                app.panel.as_ref().map(|p| p.ready)
            );
        }
        while let Ok((dock, body)) = rx.try_recv() {
            match app.command(dock, &body) {
                Ok(true) => return Ok(()),
                Ok(false) => {}
                Err(e) if verify => return Err(e),
                Err(e) => {
                    if let Some(panel) = &app.panel {
                        panel
                            .view
                            .evaluate_script(&format!("toast({})", json!(e.to_string())))?;
                    } else {
                        crate::error(&e.to_string());
                    }
                    app.refresh(true)?;
                }
            }
        }
        unsafe {
            if GetMessageW(&mut msg, null_mut(), 0, 0) <= 0 {
                break;
            }
            if msg.hwnd == app.dock.hwnd() {
                match msg.message {
                    WM_TIMER if msg.wParam == 1 => app.refresh(false)?,
                    WM_TIMER if msg.wParam == 2 => app.dock.animate(),
                    REOPEN if !verify => app.open("style")?,
                    WM_CLOSE => break,
                    _ => {}
                }
            }
            if (msg.message == WM_CLOSE || (msg.message == WAKE && msg.wParam == 1))
                && app.panel.as_ref().is_some_and(|s| s.hwnd() == msg.hwnd)
            {
                app.panel = None;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ensure!(!verify, "검사가 중단되었습니다.");
    Ok(())
}
