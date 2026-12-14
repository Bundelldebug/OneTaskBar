use crate::{
    brightness::Display,
    devices::{self, Plans},
    host::WAKE,
    inbox,
    personalize::Wallpaper,
    sound::Mixer,
    updates,
};
use serde_json::{Value, json};
use std::{
    collections::BTreeMap,
    sync::mpsc,
    thread,
    time::{Duration, Instant},
};
use windows::{
    Devices::Radios::{Radio, RadioAccessStatus, RadioKind},
    UI::Notifications::Management::{
        UserNotificationListener as Listener, UserNotificationListenerAccessStatus as Access,
    },
    Win32::System::WinRT::{RO_INIT_MULTITHREADED, RoInitialize},
};
use windows_sys::Win32::{Foundation::HWND, UI::WindowsAndMessaging::PostMessageW};

pub enum Request {
    History(Option<String>),
    Controls,
    Radio(RadioKind, bool),
    Brightness(u8),
    Sound,
    Volume(bool, usize, u8),
    Plan(usize),
    Inbox,
    Connect(bool),
    Dismiss(Vec<(u32, i64)>),
    Appearance(bool),
    Refresh,
    Error(&'static str),
}
#[derive(Clone)]
struct Bus {
    window: isize,
    tx: mpsc::Sender<(&'static str, Value)>,
}
impl Bus {
    fn send(&self, key: &'static str, data: Value) {
        if self.tx.send((key, data)).is_ok() {
            unsafe {
                PostMessageW(self.window as HWND, WAKE, 0, 0);
            }
        }
    }
    fn error(&self, msg: &str) {
        self.send("error", json!(msg));
    }
}

pub struct Services {
    pub wireless: crate::wireless::Wireless,
    commands: Option<mpsc::Sender<Request>>,
    events: mpsc::Receiver<(&'static str, Value)>,
    prompting: std::sync::Arc<std::sync::atomic::AtomicBool>,
    cache: BTreeMap<&'static str, Value>,
}
impl Services {
    pub fn new(hwnd: HWND, verify: bool, enabled: bool, wallpaper: bool) -> Self {
        let (send, events) = mpsc::channel();
        let (commands, input) = mpsc::channel();
        let prompting = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
        let radio_bus = Bus {
            window: hwnd as isize,
            tx: send.clone(),
        };
        let wireless = crate::wireless::Wireless::new(
            move |value| radio_bus.send("air", value),
            prompting.clone(),
        );
        if !verify {
            let bus = Bus {
                tx: send,
                window: hwnd as isize,
            };
            thread::spawn(move || work(bus, input, enabled, wallpaper));
        }
        Self {
            commands: (!verify).then_some(commands),
            events,
            prompting,
            wireless,
            cache: BTreeMap::new(),
        }
    }
    pub fn request(&self, cmd: Request) {
        if let Some(tx) = &self.commands {
            let _ = tx.send(cmd);
        }
    }
    pub fn prompting(&self) -> bool {
        self.prompting.load(std::sync::atomic::Ordering::Acquire)
    }
    // Permission prompts must originate on the interactive STA. The wait belongs
    // on a separate apartment, so the UI can process the Windows consent dialog.
    pub fn consent(&self, radio: Option<(RadioKind, bool)>) {
        if self.prompting() {
            return;
        }
        let prompting = self.prompting.clone();
        let Some(tx) = self.commands.clone() else {
            return;
        };
        if let Some((kind, on)) = radio {
            let Ok(op) = Radio::RequestAccessAsync() else {
                self.request(Request::Error("무선 장치 접근을 요청할 수 없습니다."));
                return;
            };
            prompting.store(true, std::sync::atomic::Ordering::Release);
            thread::spawn(move || {
                let _ = unsafe { RoInitialize(RO_INIT_MULTITHREADED) };
                let cmd = if op.get().ok() == Some(RadioAccessStatus::Allowed) {
                    Request::Radio(kind, on)
                } else {
                    Request::Error("Windows에서 무선 장치 접근을 허용하지 않았습니다.")
                };
                prompting.store(false, std::sync::atomic::Ordering::Release);
                let _ = tx.send(cmd);
            });
        } else {
            let Ok(op) = Listener::Current().and_then(|v| v.RequestAccessAsync()) else {
                self.request(Request::Error(
                    "알림 연결에는 패키지 설치와 Windows 권한이 필요합니다.",
                ));
                return;
            };
            prompting.store(true, std::sync::atomic::Ordering::Release);
            thread::spawn(move || {
                let _ = unsafe { RoInitialize(RO_INIT_MULTITHREADED) };
                let allowed = op.get().ok() == Some(Access::Allowed);
                if !allowed {
                    let _=tx.send(Request::Error("알림에 접근할 수 없습니다. Windows 권한 또는 패키지 설치 상태를 확인하세요."));
                }
                prompting.store(false, std::sync::atomic::Ordering::Release);
                let _ = tx.send(Request::Connect(allowed));
            });
        }
    }
    pub fn control(&self, v: &Value) -> anyhow::Result<()> {
        let id = v["id"].as_u64().unwrap_or(u64::MAX) as usize;
        let level = || {
            v["value"]
                .as_u64()
                .filter(|n| *n <= 100)
                .map(|n| n as u8)
                .ok_or_else(|| anyhow::anyhow!("올바르지 않은 값입니다."))
        };
        match v["key"].as_str().unwrap_or("") {
            "controls" => self.request(Request::Controls),
            "sound" => self.request(Request::Sound),
            "plan" => self.request(Request::Plan(id)),
            "output" => self.request(Request::Volume(true, id, 0)),
            "level" => self.request(Request::Volume(false, id, level()?)),
            "brightness" => self.request(Request::Brightness(level()?)),
            "inbox" => self.request(Request::Inbox),
            "connect" => self.consent(None),
            "disconnect" => self.request(Request::Connect(false)),
            "refresh" => self.request(Request::Refresh),
            "dismiss" => self.request(Request::Dismiss(serde_json::from_value(
                v["items"].clone(),
            )?)),
            key @ ("wifi" | "bluetooth") => {
                if let Some(on) = v["value"].as_bool() {
                    self.consent(Some((
                        if key == "wifi" {
                            RadioKind::WiFi
                        } else {
                            RadioKind::Bluetooth
                        },
                        on,
                    )));
                }
            }
            _ => {}
        }
        Ok(())
    }

    pub fn next(&mut self) -> Option<(&'static str, Value)> {
        while let Ok((key, data)) = self.events.try_recv() {
            if !matches!(key, "error" | "connected" | "clipboard" | "air") {
                if !matches!(key, "restart" | "available") && self.cache.get(key) == Some(&data) {
                    continue;
                }
                self.cache.insert(key, data.clone());
            }
            return Some((key, data));
        }
        None
    }
    pub fn snapshot(&self, details: bool) -> String {
        let mut result = String::new();
        for (key, data) in &self.cache {
            result.push_str(&script(key, data, details));
        }
        result
    }
}

pub fn script(key: &str, data: &Value, details: bool) -> String {
    if !details && key == "inbox" {
        let count = data["items"].as_array().map_or(0, Vec::len);
        return format!("observe('count',{count});");
    }
    if !details && !matches!(key, "seed" | "restart") {
        return String::new();
    }
    format!("observe({},{data});", json!(key))
}

fn work(bus: Bus, input: mpsc::Receiver<Request>, mut enabled: bool, mut automatic: bool) {
    let _ = unsafe { RoInitialize(RO_INIT_MULTITHREADED) };
    let mut display = None;
    let mut mixer = Mixer::default();
    let mut power = Plans::default();
    let mut wallpaper = Wallpaper::default();
    let mut next_system = Instant::now();
    let mut next_inbox = Instant::now();
    let mut next_wall = Instant::now();
    let mut notices = vec![];
    let mut pending = None;
    let checking = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
    let mut last_seed = None;
    let mut last_restart = None;
    let mut inbox_state = "off";
    loop {
        match pending.take() {
            Some(Request::Refresh) => {
                next_system = Instant::now();
                last_restart = None;
                if !checking.swap(true, std::sync::atomic::Ordering::AcqRel) {
                    let sender = bus.clone();
                    let checking = checking.clone();
                    thread::spawn(move || {
                        let initialized = unsafe { RoInitialize(RO_INIT_MULTITHREADED) }.is_ok();
                        let count = if initialized {
                            let n = updates::available().ok();
                            unsafe {
                                windows::Win32::System::WinRT::RoUninitialize();
                            }
                            n
                        } else {
                            None
                        };
                        checking.store(false, std::sync::atomic::Ordering::Release);
                        sender.send("available", json!(count));
                    });
                }
            }
            Some(Request::Appearance(on)) => {
                automatic = on;
                next_wall = Instant::now();
            }
            Some(Request::Connect(ok)) => {
                enabled = ok;
                bus.send("connected", json!(ok));
                if !enabled {
                    notices.clear();
                    inbox_state = "off";
                    bus.send("inbox", json!({"state":"off","items":[]}));
                }
                next_inbox = Instant::now();
            }
            Some(Request::Inbox) => next_inbox = Instant::now(),
            Some(Request::Dismiss(ids)) if enabled => {
                for (id, time) in ids.into_iter().take(80) {
                    if notices
                        .iter()
                        .any(|v: &inbox::Notice| v.id == id && v.time == time)
                        && !inbox::dismiss(id, time)
                    {
                        bus.error("일부 알림을 지우지 못했습니다.");
                        break;
                    }
                }
                next_inbox = Instant::now();
            }
            Some(Request::Radio(kind, value)) => match devices::radios(Some((kind, value))) {
                Ok(state) => bus.send("radios", state),
                Err(_) => bus
                    .error("장치 상태를 변경할 수 없습니다. 비행기 모드와 장치 권한을 확인하세요."),
            },
            Some(Request::History(select)) => {
                let data = crate::clipboard::history(select.as_deref())
                    .unwrap_or_else(|_| json!({"message":"클립보드 기록을 읽을 수 없습니다."}));
                bus.send("clipboard", data);
            }
            Some(Request::Controls) => {
                bus.send("radios", devices::radios(None).unwrap_or(Value::Null));
                bus.send("plans", power.read());
                let result = Display::probe();
                display = result.map(|r| r.0);
                bus.send("brightness", json!(result.map(|r| r.1)));
            }
            Some(Request::Brightness(value)) => match display.and_then(|d| d.set(value)) {
                Some(level) => bus.send("brightness", json!(level)),
                None => {
                    bus.error("디스플레이가 밝기 변경을 지원하지 않습니다.");
                    bus.send("brightness", Value::Null);
                }
            },
            Some(Request::Plan(id)) => {
                if !power.apply(id) {
                    bus.error("전원 관리 옵션을 바꾸지 못했습니다.");
                }
                bus.send("plans", power.read());
            }
            Some(Request::Volume(output, id, value)) => {
                if let Err(e) = mixer.change(output, id, value) {
                    bus.error(&e.to_string());
                }
                bus.send("sound", mixer.read().unwrap_or(Value::Null));
            }
            Some(Request::Sound) => {
                bus.send("sound", mixer.read().unwrap_or(Value::Null));
            }
            Some(Request::Error(msg)) => bus.error(msg),
            _ => {}
        }
        let now = Instant::now();
        if now >= next_system {
            let result = updates::restart();
            if last_restart != Some(result) {
                bus.send("restart", json!(result));
                last_restart = Some(result);
            }
            next_system = now + Duration::from_secs(60);
        }
        if automatic && now >= next_wall {
            let seed = wallpaper.sample();
            if last_seed != Some(seed) {
                bus.send("seed", json!(seed));
                last_seed = Some(seed);
            }
            next_wall = now + Duration::from_secs(12);
        }
        if enabled && now >= next_inbox {
            match inbox::list() {
                Ok(items) => {
                    if items != notices || inbox_state != "on" {
                        inbox_state = "on";
                        bus.send("inbox", json!({"state":"on","items":items}));
                    }
                    notices = items;
                }
                Err(state) => {
                    notices.clear();
                    if state != inbox_state {
                        inbox_state = state;
                        bus.send("inbox", json!({"state":state,"items":[]}));
                    }
                }
            }
            next_inbox = now + Duration::from_secs(8);
        }
        let mut next = next_system;
        if automatic {
            next = next.min(next_wall);
        }
        if enabled {
            next = next.min(next_inbox);
        }
        pending = match input.recv_timeout(next.saturating_duration_since(Instant::now())) {
            Ok(cmd) => Some(cmd),
            Err(mpsc::RecvTimeoutError::Timeout) => None,
            Err(_) => break,
        };
    }
}

#[test]
#[ignore = "read-only device availability probe on a Windows desktop"]
fn probe_readonly() {
    unsafe {
        RoInitialize(RO_INIT_MULTITHREADED).unwrap();
    }
    let update = updates::restart().is_some();
    let catalog = updates::available().is_ok();
    let plan = Plans::default()
        .read()
        .as_array()
        .is_some_and(|list| !list.is_empty());
    let radios = devices::radios(None).is_ok();
    let audio = Mixer::default()
        .read()
        .map(|v| v["outputs"].as_array().is_some_and(|a| !a.is_empty()));
    let brightness = Display::probe().is_some();
    println!(
        "Available APIs: Update {update}, cached catalog {catalog}, plans {plan}, radios {radios}, audio {audio:?}, brightness {brightness}"
    );
    unsafe {
        windows::Win32::System::WinRT::RoUninitialize();
    }
    assert!(update && plan && audio.is_ok());
}

#[test]
fn status_never_receives_notification_content() {
    let test = json!({"items":[{"title":"sensitive"}]});
    assert_eq!(script("inbox", &test, false), "observe('count',1);");
    assert!(script("inbox", &test, true).contains("sensitive"));
}
