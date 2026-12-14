use crate::{
    edges::{self, Desktop},
    guard,
    host::*,
    icons::Icons,
    live::{self, Monitor, Status},
    model::*,
    shell::{self, Task},
};
use anyhow::{Result, bail, ensure};
use serde_json::{Value, json};
use std::ptr::null_mut;
use std::{
    path::{Path, PathBuf},
    sync::mpsc,
    time::{Duration, Instant},
};
use windows_sys::Win32::UI::{HiDpi::*, Input::KeyboardAndMouse::*, WindowsAndMessaging::*};

struct Session {
    profile: Profile,
    dir: PathBuf,
    desktop: Desktop,
    preview: Option<crate::preview::Preview>,
    dock: Surface,
    upper: Surface,
    last_upper: String,
    popup: Option<Surface>,
    target: Value,
    live: Option<Monitor>,
    status: Status,
    focus: crate::focus::Focus,
    collapsed: bool,
    fullscreen: bool,
    rendered: [bool; 2],
    panel: Option<Surface>,
    page: String,
    tx: Channel,
    icons: Icons,
    tasks: Vec<Task>,
    catalog: crate::catalog::Catalog,
    active: isize,
    popup_page: String,
    dark: bool,
    reduced: bool,
    verify: bool,
    checked: [bool; 4],
}

fn item(path: &Path, icons: &mut Icons) -> Value {
    json!({"name":shell::label(path),"icon":icons.get(path)})
}

impl Session {
    fn open(&mut self, page: &str) -> Result<()> {
        self.page = page.to_owned();
        if self.panel.is_none() {
            self.panel = Some(Surface::new(
                Role::Panel,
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

    fn pop(&mut self, page: &str, target: Value) -> Result<()> {
        if self.popup.is_some() && self.popup_page == page && self.target == target && !self.verify
        {
            self.popup = None;
            return Ok(());
        }
        self.target = target;
        self.popup_page = page.to_owned();
        if self.popup.is_none() {
            self.popup = Some(Surface::new(
                Role::Popup,
                self.dir.clone(),
                self.tx.clone(),
                self.verify,
            )?);
        }
        self.present()
    }

    fn present(&mut self) -> Result<()> {
        let Some(window) = &mut self.popup else {
            return Ok(());
        };
        let [left, top, right, bottom] = shell::work();
        let dpi = unsafe { GetDpiForSystem() } as i32;
        let px = |v: i32| (v * dpi + 48) / 96;
        let (w, h) = match self.popup_page.as_str() {
            "find" => (640, 570),
            "tools" => (414, 566),
            "widgets" => (440, 648),
            "calendar" => (396, 460),
            "group" => (410, 350),
            "menu" => (282, 246),
            _ => (340, 420),
        };
        let w = px(w).min(right - left - 16).max(1);
        let h = px(h).min(bottom - top - 16).max(1);
        let mut cursor = windows_sys::Win32::Foundation::POINT::default();
        unsafe {
            GetCursorPos(&mut cursor);
        }
        let x = match self.popup_page.as_str() {
            "tools" => right - w - 8,
            "widgets" => left + 8,
            "calendar" => left + 8,
            "find" => (left + right - w) / 2,
            _ => (cursor.x - w / 2).clamp(left, (right - w).max(left)),
        };
        let near_top = matches!(self.popup_page.as_str(), "calendar" | "tools")
            && self.profile.options.status
            || self.profile.options.top && !self.profile.options.status;
        let y = if near_top {
            top + 8
        } else {
            (bottom - h - 8).min(self.desktop.bar[1] - h - 8).max(top)
        };
        window.position([x, y, w, h], false);
        if window.ready {
            window.view.evaluate_script(&format!(
                "flyout({},{})",
                json!(self.popup_page),
                self.target
            ))?;
            if !self.verify {
                window.show_panel();
            }
        }
        Ok(())
    }

    fn send_focus(&mut self, force: bool) -> Result<()> {
        if let Some(reading) = self.focus.update(Instant::now(), force) {
            let script = format!("focusUpdate({})", json!(reading));
            for s in std::iter::once(&self.upper)
                .chain(self.popup.iter())
                .filter(|s| s.ready)
            {
                s.view.evaluate_script(&script)?;
            }
        }
        Ok(())
    }

    fn send_status(&self) -> Result<()> {
        let msg = format!("liveUpdate({})", json!(self.status));
        for s in std::iter::once(&self.upper)
            .chain(self.popup.iter())
            .chain(self.panel.iter())
            .filter(|s| s.ready)
        {
            s.view.evaluate_script(&msg)?;
        }
        Ok(())
    }

    fn refresh(&mut self, force: bool) -> Result<()> {
        let foreground = unsafe { GetForegroundWindow() };
        let own = foreground == self.dock.hwnd()
            || foreground == self.upper.hwnd()
            || self.popup.as_ref().is_some_and(|p| p.hwnd() == foreground)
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
        let changed = self.icons.drain()
            || force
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
        if self.tasks.is_empty()
            && !self.verify
            && !self.dock.ready
            && !self.upper.ready
            && self.panel.is_none()
        {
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
        let mut groups = std::collections::HashMap::new();
        let leaders: Vec<_> = self
            .tasks
            .iter()
            .map(|t| match &t.path {
                Some(path) => *groups.entry(path).or_insert(t.id),
                None => t.id,
            })
            .collect();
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
            .zip(matched).zip(leaders)
            .map(|((t, pinned),leader)| {
                json!({"name":t.title,"task":t.id,"active":t.id==active,"matched":pinned,"leader":leader,
                "canPin":t.path.as_deref().is_some_and(supported),
                "icon":t.path.as_deref().map(|p|self.icons.get(p)).unwrap_or_default()})
            })
            .collect();
        if self.upper.ready {
            let focused: Vec<_> = running
                .iter()
                .filter(|t| t["active"] == true)
                .take(1)
                .collect();
            let header =
                json!({"options":opts,"dark":dark,"reduced":reduced,"running":focused,"pins":[]});
            let msg = format!("update({header})");
            if msg != self.last_upper {
                self.upper.view.evaluate_script(&msg)?;
                self.last_upper = msg;
            }
        }
        let data = json!({"options":opts,"failed":self.desktop.failed,"dark":dark,"reduced":reduced,"pins":pins,"running":running});
        if self.verify && self.dock.ready && self.panel.as_ref().is_some_and(|s| s.ready) {
            // The isolated fixture never enumerates the user's windows or shortcuts.
            std::fs::write(self.dir.join("fixture.json"), serde_json::to_vec(&data)?)?;
        }
        let script = format!("update({data})");
        for s in std::iter::once(&self.dock)
            .chain(self.popup.iter())
            .chain(self.panel.iter())
            .filter(|s| s.ready)
        {
            s.view.evaluate_script(&script)?;
        }
        Ok(())
    }

    fn place(&mut self, hide: bool) {
        self.fullscreen = hide;
        if hide {
            self.preview = None;
        }
        let opts = &self.profile.options;
        let live = !self.verify && self.rendered == [true, true];
        self.desktop
            .arrange(opts, self.dock.hwnd(), self.upper.hwnd(), live);
        self.dock
            .position(self.desktop.bar, !opts.reduce && !self.reduced && !hide);
        if opts.status {
            self.upper.position(self.desktop.status, false);
        }
        if live {
            self.upper.visible(opts.status && !hide);
            self.reveal();
        }
    }

    fn reveal(&mut self) {
        if self.verify || self.rendered != [true, true] {
            return;
        }
        let opts = &self.profile.options;
        self.collapsed = self.desktop.collapsed(
            opts.autohide && self.popup.is_none(),
            opts.top && !opts.status,
        );
        self.dock
            .visible(!self.collapsed && !self.fullscreen && self.desktop.peek.is_none());
    }

    fn change(&mut self, next: Profile) -> Result<()> {
        next.save(&self.dir.join("profile.json"))
            .map_err(|_| anyhow::anyhow!("설정을 저장하지 못했습니다."))?;
        if self.profile.options.media != next.options.media {
            if let Some(worker) = &self.live {
                worker.send("media", next.options.media as u8);
            }
        }
        self.profile = next;
        self.refresh(true)
    }

    fn command(&mut self, role: Role, body: &str) -> Result<bool> {
        let dock = matches!(role, Role::Dock | Role::Status);
        let popup = role == Role::Popup;
        let v: Value = serde_json::from_str(body)?;
        let action = v["action"].as_str().unwrap_or("");
        let n = v["id"].as_u64().map(|i| i as usize).unwrap_or(usize::MAX);
        if action == "ready" {
            match role {
                Role::Dock => self.dock.ready = true,
                Role::Status => self.upper.ready = true,
                Role::Popup => {
                    if let Some(s) = &mut self.popup {
                        s.ready = true;
                    }
                    self.present()?;
                }
                Role::Panel => {
                    if let Some(s) = &mut self.panel {
                        s.ready = true;
                        if !self.verify {
                            s.show_panel();
                        }
                        s.view
                            .evaluate_script(&format!("go({})", json!(self.page)))?;
                    }
                }
            }
            self.refresh(true)?;
            self.send_status()?;
            self.send_focus(true)?;
            return Ok(false);
        }
        if action == "rendered" && dock {
            self.rendered[(role == Role::Status) as usize] = true;
            self.refresh(true)?;
            return Ok(false);
        }
        if self.verify {
            if action == "checked" {
                ensure!(v["ok"] == true, "화면 검사 실패 {role:?} {v}");
                self.checked[role as usize] = true;
            }
            return Ok(self.checked == [true; 4]);
        }
        if popup && self.popup.is_none() || role == Role::Panel && self.panel.is_none() {
            return Ok(false);
        }
        if action == "hover" && dock {
            self.preview = None;
            if !self.fullscreen && self.popup.is_none() && self.profile.options.previews {
                if let Some(t) = self.tasks.iter().find(|t| t.id == n as isize) {
                    self.preview = crate::preview::Preview::show(
                        t,
                        self.desktop.bar,
                        self.profile.options.top && !self.profile.options.status,
                    );
                }
            }
            return Ok(false);
        }
        self.preview = None;
        let mut next = self.profile.clone();
        match action {
            "leave" => {}
            "open" => {
                let page = v["page"].as_str().unwrap_or("");
                match page {
                    "find" | "tools" | "calendar" | "group" | "menu" | "widgets" => {
                        self.pop(page, v["target"].clone())?
                    }
                    "style" | "pins" | "bar" | "about" => {
                        self.popup = None;
                        self.open(page)?;
                    }
                    _ => bail!("알 수 없는 화면입니다."),
                }
            }
            "timer" if popup => {
                self.focus
                    .command(v["op"].as_str().unwrap_or(""), n as u32, Instant::now());
                self.send_focus(true)?;
            }
            "shortcut" => {
                self.popup = None;
                live::shortcut(v["key"].as_str().unwrap_or(""))?;
            }
            "peek" => {
                self.popup = None;
                self.desktop.peek();
                self.reveal();
            }
            "volume" | "mute" | "play" | "prev" | "next" => {
                if let Some(m) = &self.live {
                    m.send(action, n.min(100) as u8);
                }
            }
            "move" if dock => {
                let to = v["to"].as_u64().unwrap_or(u64::MAX) as usize;
                if n < next.pins.len() && to < next.pins.len() {
                    let pin = next.pins.remove(n);
                    next.pins.insert(to, pin);
                    self.change(next)?;
                }
            }
            "settings" if !dock => {
                let opts: Options = serde_json::from_value(v["options"].clone())?;
                ensure!(opts.valid(), "잘못된 설정입니다.");
                next.options = opts;
                self.change(next)?;
            }
            "choose" if !dock => {
                if let Some(path) = shell::choose(
                    self.panel
                        .as_ref()
                        .ok_or_else(|| anyhow::anyhow!("설정 창을 여세요."))?
                        .hwnd(),
                ) {
                    next.add(path)?;
                    self.change(next)?;
                }
            }
            "catalog" if !dock => self.catalog.request(),
            "recent" if !dock => {
                let path = self.catalog.path(n, true)?;
                shell::launch(path)?;
                if popup {
                    self.popup = None;
                } else {
                    self.panel = None;
                }
            }
            "pinLink" | "link" if !dock => {
                let path = self.catalog.path(n, false)?;
                if action == "link" {
                    shell::launch(path)?;
                    if popup {
                        self.popup = None;
                    } else {
                        self.panel = None;
                    }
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
                        if popup {
                            self.popup = None;
                        } else {
                            self.panel = None;
                        }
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
                            if popup {
                                self.popup = None;
                            } else {
                                self.panel = None;
                            }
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
                    "startup" => "ms-settings:startupapps",
                    "mixer" => "ms-settings:apps-volume",
                    "power" => "ms-settings:powersleep",
                    "focus" => "ms-settings:quiethours",
                    "notifications" => "ms-settings:notifications",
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
            "close" if popup => self.popup = None,
            "close" if !dock => self.panel = None,
            "exit" if !dock => return Ok(true),
            _ => {}
        }
        if popup && matches!(action, "pinTask" | "remove" | "settings") {
            self.popup = None;
        }
        Ok(false)
    }
}

pub fn run(dir: PathBuf, verify: bool) -> Result<()> {
    std::fs::create_dir_all(&dir)?;
    if verify {
        guard::verify()?;
    }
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
    let dock = Surface::new(Role::Dock, dir.clone(), tx.clone(), verify)?;
    let upper = Surface::new(Role::Status, dir.clone(), tx.clone(), verify)?;
    let live = (!verify).then(|| Monitor::new(profile.options.media));
    let mut app = Session {
        dir,
        profile,
        desktop: Desktop::default(),
        preview: None,
        dock,
        upper,
        last_upper: String::new(),
        popup: None,
        target: Value::Null,
        live,
        status: Status::default(),
        focus: Default::default(),
        fullscreen: false,
        collapsed: false,
        rendered: [false; 2],
        panel: None,
        page: "style".into(),
        tx,
        icons: Icons::new(verify),
        tasks: vec![],
        catalog: Default::default(),
        active: 0,
        popup_page: String::new(),
        dark: false,
        reduced: false,
        verify,
        checked: [false; 4],
    };
    if first {
        app.open("style")?;
    }
    if verify {
        app.pop("tools", Value::Null)?;
    }
    if !verify {
        unsafe {
            RegisterHotKey(
                app.dock.hwnd(),
                51,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
                VK_SPACE as u32,
            );
            RegisterHotKey(
                app.dock.hwnd(),
                52,
                MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT,
                VK_L as u32,
            );
        }
    }
    let sample = verify && std::env::args().nth(2).as_deref() == Some("--sample");
    let mut sample_since: Option<Instant> = None;
    let mut auto_timer = false;
    let mut msg = MSG::default();
    let start = Instant::now();
    unsafe {
        ensure!(SetTimer(app.dock.hwnd(), 1, 750, None) != 0, "타이머 오류");
    }
    loop {
        if sample_since.is_some_and(|since| since.elapsed() >= Duration::from_secs(18)) {
            return Ok(());
        }
        if verify && sample_since.is_none() && start.elapsed() > Duration::from_secs(40) {
            bail!(
                "WebView 검사 시간 초과 {:?}, ready {} {:?}",
                app.checked,
                app.dock.ready,
                app.panel.as_ref().map(|p| p.ready)
            );
        }
        if !verify && app.profile.options.autohide != auto_timer {
            auto_timer = app.profile.options.autohide;
            unsafe {
                if auto_timer {
                    SetTimer(app.dock.hwnd(), 3, 90, None);
                } else {
                    KillTimer(app.dock.hwnd(), 3);
                }
            }
        }
        while let Ok((dock, body)) = rx.try_recv() {
            match app.command(dock, &body) {
                Ok(true) if sample => {
                    app.panel = None;
                    app.popup = None;
                    sample_since = Some(Instant::now());
                    std::fs::write(app.dir.join("sample-ready"), std::process::id().to_string())?;
                }
                Ok(true) => return Ok(()),
                Ok(false) => {}
                Err(e) if verify => return Err(e),
                Err(e) => {
                    if let Some(panel) = app.popup.as_ref().or(app.panel.as_ref()) {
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
            if let Some(script) = app.catalog.update() {
                for s in app.panel.iter().chain(app.popup.iter()).filter(|s| s.ready) {
                    s.view.evaluate_script(&script)?;
                }
            }
            if GetMessageW(&mut msg, null_mut(), 0, 0) <= 0 {
                break;
            }
            if msg.message == edges::REFLOW || msg.message == edges::RESTART {
                app.desktop.invalidate(msg.message == edges::RESTART);
            }
            if app.popup.as_ref().is_some_and(|s| s.hwnd() == msg.hwnd)
                && (msg.message == DISMISS || msg.message == WM_CLOSE)
            {
                app.popup = None;
                continue;
            }
            if msg.hwnd == app.dock.hwnd() {
                match msg.message {
                    WM_HOTKEY if !verify && msg.wParam == 51 => app.pop("find", Value::Null)?,
                    WM_HOTKEY if !verify && msg.wParam == 52 => break,
                    WM_TIMER if msg.wParam == 1 => {
                        app.refresh(false)?;
                        app.send_focus(false)?;
                        if let Some(status) = app.live.as_ref().and_then(Monitor::read) {
                            app.status = status;
                            app.send_status()?;
                        }
                    }
                    WM_TIMER if msg.wParam == 3 => app.reveal(),
                    WM_TIMER if msg.wParam == 2 => app.dock.animate(),
                    REOPEN if !verify => app.open("style")?,
                    WAKE if msg.wParam == 1 => break,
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
