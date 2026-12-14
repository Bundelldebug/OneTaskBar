use crate::{
    edges::{self, Desktop},
    guard,
    host::*,
    icons::Icons,
    live::{self, Monitor, Status},
    model::*,
    services::{self, Request, Services},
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
    services: Services,
    retiring: Option<Instant>,
    profile: Profile,
    dir: PathBuf,
    desktop: Desktop,
    preview: Option<crate::preview::Preview>,
    dock: Surface,
    upper: Surface,
    last_upper: String,
    shown_page: String,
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
    popup_space: [i32; 4],
    popup_top: bool,
    dark: bool,
    reduced: bool,
    verify: bool,
    checked: [bool; 4],
}

fn fitted([x, y, w, h]: [i32; 4], top: bool, content: i32, dpi: i32) -> [i32; 4] {
    let height = ((content.max(112) * dpi + 95) / 96).min(h);
    [x, if top { y } else { y + h - height }, w, height]
}
#[test]
fn sheet_bounds_stay_anchored_and_cap_overflow() {
    assert_eq!(fitted([4, 20, 500, 700], true, 325, 120), [4, 20, 500, 407]);
    assert_eq!(
        fitted([4, 20, 500, 700], false, 325, 120),
        [4, 313, 500, 407]
    );
    assert_eq!(
        fitted([4, 20, 500, 700], true, 1000, 192),
        [4, 20, 500, 700]
    );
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
        if self.retiring.is_none()
            && self.popup.is_some()
            && self.popup_page == page
            && self.target == target
            && !self.verify
        {
            return self.dismiss();
        }
        self.retiring = None;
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

    fn dismiss(&mut self) -> Result<()> {
        if self.retiring.is_some() {
            return Ok(());
        }
        if let Some(p) = &self.popup {
            if p.ready && !self.profile.options.reduce && !self.reduced {
                self.retiring = Some(Instant::now());
                p.view.evaluate_script("retire()")?;
                return Ok(());
            }
            self.popup = None;
        }
        Ok(())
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
            "player" => (404, 192),
            "tools" | "notices" | "clipboard" => (436, 636),
            "updates" => (414, 398),
            "overview" => (496, 512),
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
            "tools" | "notices" | "clipboard" | "updates" => right - w - 8,
            "widgets" => left + 8,
            "calendar" => left + 8,
            "find" | "player" => (left + right - w) / 2,
            _ => (cursor.x - w / 2).clamp(left, (right - w).max(left)),
        };
        let near_top = matches!(
            self.popup_page.as_str(),
            "calendar" | "tools" | "notices" | "clipboard" | "updates" | "player"
        ) && self.profile.options.status
            || self.profile.options.top && !self.profile.options.status;
        let y = if near_top {
            top + if self.popup_page == "player" {
                0
            } else {
                px(3)
            }
        } else {
            (bottom - h - 8).min(self.desktop.bar[1] - h - 8).max(top)
        };
        self.popup_space = [x, y, w, h];
        self.popup_top = near_top;
        let animate = self.popup_page != "player"
            && window.ready
            && !self.verify
            && !self.reduced
            && !self.profile.options.reduce
            && unsafe { IsWindowVisible(window.hwnd()) } == 0;
        let start = if animate {
            y + if near_top { -px(22) } else { px(22) }
        } else {
            y
        };
        window.position([x, start, w, h], false);
        if window.ready {
            window.view.evaluate_script(&format!(
                "flyout({},{},{near_top})",
                json!(self.popup_page),
                self.target
            ))?;
            if !self.verify {
                window.show_panel();
                if animate {
                    window.position([x, y, w, h], true);
                }
            }
        }
        Ok(())
    }

    fn send_focus(&mut self, force: bool) -> Result<()> {
        if let Some(reading) = self.focus.update(Instant::now(), force) {
            let script = format!("focusUpdate({})", json!(reading));
            for s in std::iter::once(&self.upper)
                .chain(self.popup.iter())
                .chain(self.panel.iter())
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
            if s.last_cover.borrow().as_ref() != self.status.cover.as_ref() {
                let image = self.status.cover.as_deref().unwrap_or("");
                s.view
                    .evaluate_script(&format!("artwork({})", json!(image)))?;
                s.last_cover.replace(self.status.cover.clone());
            }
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
        if self.profile.options.media != next.options.media
            && let Some(worker) = &self.live
        {
            worker.send("media", next.options.media as u32);
        }
        if self.profile.options.wallpaper != next.options.wallpaper {
            self.services
                .request(Request::Appearance(next.options.wallpaper));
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
            let view = match role {
                Role::Dock => Some(&self.dock),
                Role::Status => Some(&self.upper),
                Role::Panel => self.panel.as_ref(),
                Role::Popup => self.popup.as_ref(),
            };
            if let Some(v) = view {
                v.view.evaluate_script(&self.services.snapshot(!dock))?;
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
            if !self.fullscreen
                && self.popup.is_none()
                && self.profile.options.previews
                && let Some(t) = self.tasks.iter().find(|t| t.id == n as isize)
            {
                self.preview = crate::preview::Preview::show(
                    t,
                    self.desktop.bar,
                    self.profile.options.top && !self.profile.options.status,
                );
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
                    "find" | "tools" | "calendar" | "group" | "menu" | "widgets" | "notices"
                    | "clipboard" | "updates" | "overview" | "player" => {
                        self.pop(page, v["target"].clone())?
                    }
                    "style" | "pins" | "bar" | "about" => {
                        self.dismiss()?;
                        self.open(page)?;
                    }
                    _ => bail!("알 수 없는 화면입니다."),
                }
            }
            "fit"
                if popup
                    && v["page"] == self.popup_page
                    && self.retiring.is_none()
                    && matches!(
                        self.popup_page.as_str(),
                        "tools" | "calendar" | "notices" | "clipboard" | "updates"
                    ) =>
            {
                if let Some(window) = self.popup.as_mut() {
                    let dpi = unsafe { GetDpiForWindow(window.hwnd()) } as i32;
                    let bounds = fitted(self.popup_space, self.popup_top, n.min(4096) as i32, dpi);
                    window.position(bounds, false);
                }
            }
            "timer" if popup => {
                self.focus
                    .command(v["op"].as_str().unwrap_or(""), n as u32, Instant::now());
                self.send_focus(true)?;
            }
            "shortcut" => {
                self.dismiss()?;
                live::shortcut(v["key"].as_str().unwrap_or(""))?;
            }
            "peek" => {
                self.dismiss()?;
                self.desktop.peek();
                self.reveal();
            }
            "seek" if popup && self.popup_page == "player" && n <= u32::MAX as usize => {
                if let Some(m) = &self.live {
                    m.send("seek", n as u32);
                }
            }
            "volume" | "mute" | "play" | "prev" | "next" => {
                if let Some(m) = &self.live {
                    m.send(action, n.min(100) as u32);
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
                    self.dismiss()?;
                } else {
                    self.panel = None;
                }
            }
            "pinLink" | "link" if !dock => {
                let path = self.catalog.path(n, false)?;
                if action == "link" {
                    shell::launch(path)?;
                    if popup {
                        self.dismiss()?;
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
                            self.dismiss()?;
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
                                self.dismiss()?;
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
            "history" if popup && self.popup_page == "clipboard" => {
                self.services
                    .request(Request::History(v["item"].as_str().map(str::to_owned)));
            }
            "capture" if popup && self.popup_page == "tools" => {
                if let Some(p) = &self.popup {
                    p.visible(false);
                }
                self.popup = None;
                self.retiring = None;
                let ok = crate::clipboard::copy_primary(self.dock.hwnd());
                let surface = if self.profile.options.status {
                    &self.upper
                } else {
                    &self.dock
                };
                surface
                    .view
                    .evaluate_script(&format!("captureResult({ok})"))?;
            }
            "wireless" if !dock && (!popup || self.popup_page == "tools") => {
                self.services.wireless.submit(&v)
            }
            "control" if !dock => self.services.control(&v)?,
            "input" if dock => {
                if let Some(t) = self.tasks.iter().find(|t| t.id == self.active) {
                    unsafe {
                        let hwnd = t.id as _;
                        let active = GetKeyboardLayout(GetWindowThreadProcessId(hwnd, null_mut()));
                        let mut layouts = [null_mut(); 64];
                        let count =
                            GetKeyboardLayoutList(layouts.len() as i32, layouts.as_mut_ptr());
                        if count > 1 {
                            let index = layouts[..count as usize]
                                .iter()
                                .position(|&l| l == active)
                                .unwrap_or_default();
                            let next = layouts[(index + 1) % count as usize];
                            PostMessageW(hwnd, WM_INPUTLANGCHANGEREQUEST, 0, next as isize);
                        }
                    }
                }
            }
            "closed" if popup && self.retiring.is_some() => {
                self.popup = None;
                self.retiring = None;
            }
            "close" if popup => self.dismiss()?,
            "close" if !dock => self.panel = None,
            "exit" if !dock => return Ok(true),
            _ => {}
        }
        if popup
            && (matches!(action, "pinTask" | "remove")
                || action == "settings" && self.popup_page == "menu")
        {
            self.dismiss()?;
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
    let live = (!verify).then(|| Monitor::new(profile.options.media, dock.hwnd() as isize));
    let mut app = Session {
        services: Services::new(
            dock.hwnd(),
            verify,
            profile.notifications,
            profile.options.wallpaper,
        ),
        retiring: None,
        dir,
        profile,
        desktop: Desktop::default(),
        preview: None,
        dock,
        upper,
        last_upper: String::new(),
        shown_page: String::new(),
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
        popup_space: [0; 4],
        popup_top: false,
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
        if app.upper.ready {
            let shown = if app.popup.is_some() && app.retiring.is_none() {
                app.popup_page.as_str()
            } else {
                ""
            };
            if app.shown_page != shown {
                app.upper
                    .view
                    .evaluate_script(&format!("html.dataset.open={}", json!(shown)))?;
                app.shown_page = shown.to_owned();
            }
        }
        if app
            .retiring
            .is_some_and(|s| s.elapsed() >= Duration::from_millis(420))
        {
            app.popup = None;
            app.retiring = None;
        }
        while let Some((key, value)) = app.services.next() {
            if key == "clipboard" {
                if app.popup_page == "clipboard"
                    && app.retiring.is_none()
                    && let Some(s) = app.popup.as_ref().filter(|s| s.ready)
                {
                    s.view.evaluate_script(&format!("showHistory({value})"))?;
                }
                continue;
            }
            if key == "connected" {
                app.profile.notifications = value == true;
                if app.profile.save(&file).is_err() {
                    app.services
                        .request(Request::Error("알림 연결 설정을 저장하지 못했습니다."));
                }
                continue;
            }
            let summary = services::script(key, &value, false);
            for s in [&app.upper, &app.dock]
                .into_iter()
                .filter(|s| s.ready && !summary.is_empty())
            {
                s.view.evaluate_script(&summary)?;
            }
            if app.popup.is_some() || app.panel.is_some() {
                let full = services::script(key, &value, true);
                for s in app.panel.iter().chain(app.popup.iter()).filter(|s| s.ready) {
                    s.view.evaluate_script(&full)?;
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
            if msg.message == DISMISS && app.services.prompting() {
                continue;
            }
            if msg.message == edges::REFLOW || msg.message == edges::RESTART {
                app.desktop.invalidate(msg.message == edges::RESTART);
            }
            if app.popup.as_ref().is_some_and(|s| s.hwnd() == msg.hwnd)
                && (msg.message == DISMISS
                    || msg.message == WM_CLOSE
                    || (msg.message == WAKE && msg.wParam == 1))
            {
                app.dismiss()?;
                continue;
            }
            if msg.message == WM_TIMER
                && msg.wParam == 2
                && let Some(window) = app.popup.as_mut().filter(|w| w.hwnd() == msg.hwnd)
            {
                window.animate();
                continue;
            }
            if msg.hwnd == app.dock.hwnd() {
                match msg.message {
                    WM_HOTKEY if !verify && msg.wParam == 51 => app.pop("find", Value::Null)?,
                    WM_HOTKEY if !verify && msg.wParam == 52 => break,
                    WM_TIMER if msg.wParam == 1 => {
                        app.refresh(false)?;
                        app.send_focus(false)?;
                    }
                    WAKE if msg.wParam == 2 => {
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
