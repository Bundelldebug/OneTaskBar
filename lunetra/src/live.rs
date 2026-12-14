use serde::Serialize;
use std::{mem::size_of, ptr::null, sync::mpsc, thread, time::Duration};
use windows::{
    Media::Control::{
        GlobalSystemMediaTransportControlsSessionManager as Sessions,
        GlobalSystemMediaTransportControlsSessionPlaybackStatus as Playback,
    },
    Networking::Connectivity::{NetworkConnectivityLevel, NetworkInformation},
    Win32::{
        Media::Audio::{Endpoints::IAudioEndpointVolume, *},
        System::{Com::*, WinRT::*},
    },
};
use windows_sys::Win32::{
    Foundation::FILETIME,
    System::{Power::*, SystemInformation::*, Threading::GetSystemTimes},
    UI::Input::KeyboardAndMouse::*,
};

#[derive(Clone, Debug, Default, PartialEq, Serialize)]
pub struct Status {
    pub volume: Option<u8>,
    pub muted: bool,
    pub battery: Option<u8>,
    pub plugged: bool,
    pub network: &'static str,
    pub cpu: u32,
    pub ram: u32,
    pub track: String,
    pub playing: bool,
}

fn endpoint(devices: &IMMDeviceEnumerator) -> windows::core::Result<IAudioEndpointVolume> {
    unsafe {
        devices
            .GetDefaultAudioEndpoint(eRender, eMultimedia)?
            .Activate(CLSCTX_ALL, None)
    }
}
fn audio(
    devices: &IMMDeviceEnumerator,
    op: &str,
    level: u8,
    s: &mut Status,
) -> windows::core::Result<()> {
    let out = endpoint(devices)?;
    unsafe {
        if op == "volume" {
            out.SetMasterVolumeLevelScalar(level.min(100) as f32 / 100., null())?;
        }
        if op == "mute" {
            out.SetMute(!out.GetMute()?.as_bool(), null())?;
        }
        s.volume = Some((out.GetMasterVolumeLevelScalar()? * 100.).round() as u8);
        s.muted = out.GetMute()?.as_bool();
    }
    Ok(())
}

fn playback(sessions: &Sessions, op: &str, s: &mut Status) -> windows::core::Result<()> {
    let session = sessions.GetCurrentSession()?;
    match op {
        "play" => {
            session.TryTogglePlayPauseAsync()?.get()?;
        }
        "prev" => {
            session.TrySkipPreviousAsync()?.get()?;
        }
        "next" => {
            session.TrySkipNextAsync()?.get()?;
        }
        _ => {}
    }
    let meta = session.TryGetMediaPropertiesAsync()?.get()?;
    s.playing = session.GetPlaybackInfo()?.PlaybackStatus()? == Playback::Playing;
    s.track = meta.Title()?.to_string_lossy();
    if let Ok(artist) = meta.Artist() {
        if !artist.is_empty() {
            s.track.push_str(&format!(" · {artist}"));
        }
    }
    Ok(())
}

fn network() -> windows::core::Result<&'static str> {
    let net = NetworkInformation::GetInternetConnectionProfile()?;
    Ok(
        if net.GetNetworkConnectivityLevel()? != NetworkConnectivityLevel::InternetAccess {
            "offline"
        } else if net.IsWlanConnectionProfile()? {
            "wifi"
        } else {
            "wired"
        },
    )
}

fn ticks(f: FILETIME) -> u64 {
    ((f.dwHighDateTime as u64) << 32) | f.dwLowDateTime as u64
}
fn performance(last: &mut (u64, u64), s: &mut Status) {
    unsafe {
        let mut memory = MEMORYSTATUSEX {
            dwLength: size_of::<MEMORYSTATUSEX>() as u32,
            ..Default::default()
        };
        if GlobalMemoryStatusEx(&mut memory) != 0 {
            s.ram = memory.dwMemoryLoad;
        }
        let mut idle = FILETIME::default();
        let mut kernel = FILETIME::default();
        let mut user = FILETIME::default();
        if GetSystemTimes(&mut idle, &mut kernel, &mut user) != 0 {
            let all = ticks(kernel) + ticks(user);
            let elapsed = all.saturating_sub(last.0);
            let wait = ticks(idle).saturating_sub(last.1);
            if last.0 != 0 && elapsed > 0 {
                s.cpu = (100 * elapsed.saturating_sub(wait) / elapsed) as u32;
            }
            *last = (all, ticks(idle));
        }
    }
}

fn battery(s: &mut Status) {
    let mut p = SYSTEM_POWER_STATUS::default();
    if unsafe { GetSystemPowerStatus(&mut p) } != 0
        && p.BatteryFlag & 128 == 0
        && p.BatteryLifePercent <= 100
    {
        s.battery = Some(p.BatteryLifePercent);
        s.plugged = p.ACLineStatus == 1;
    }
}

pub struct Monitor {
    tx: mpsc::Sender<(String, u8)>,
    latest: std::sync::Arc<std::sync::Mutex<Option<Status>>>,
}
impl Monitor {
    pub fn new(media: bool) -> Self {
        let (tx, commands) = mpsc::channel::<(String, u8)>();
        let latest = std::sync::Arc::new(std::sync::Mutex::new(None));
        let output = latest.clone();
        thread::spawn(move || {
            let _ = unsafe { RoInitialize(RO_INIT_MULTITHREADED) };
            let devices = unsafe {
                CoCreateInstance::<_, IMMDeviceEnumerator>(&MMDeviceEnumerator, None, CLSCTX_ALL)
            }
            .ok();
            let mut sessions = None;
            let mut media = media;
            let mut last = (0, 0);
            let mut command = (String::new(), 0);
            let mut previous = None;
            loop {
                let (op, level) = &command;
                if op == "media" {
                    media = *level == 1;
                    sessions = None;
                }
                let mut s = Status::default();
                battery(&mut s);
                performance(&mut last, &mut s);
                s.network = network().unwrap_or("offline");
                if let Some(devices) = devices.as_ref() {
                    let _ = audio(devices, op, *level, &mut s);
                }
                if media {
                    if sessions.is_none() {
                        sessions = Sessions::RequestAsync().and_then(|v| v.get()).ok();
                    }
                    if let Some(m) = sessions.as_ref() {
                        let _ = playback(m, op, &mut s);
                    }
                }
                if previous.as_ref() != Some(&s) {
                    if let Ok(mut current) = output.lock() {
                        *current = Some(s.clone());
                    }
                    previous = Some(s);
                }
                command = match commands.recv_timeout(Duration::from_secs(3)) {
                    Ok(msg) => msg,
                    Err(mpsc::RecvTimeoutError::Timeout) => Default::default(),
                    Err(_) => break,
                };
            }
        });
        Self { tx, latest }
    }
    pub fn send(&self, op: &str, level: u8) {
        let _ = self.tx.send((op.into(), level));
    }
    pub fn read(&self) -> Option<Status> {
        self.latest.try_lock().ok()?.take()
    }
}

// Only fixed, user-selected Windows commands can be issued by the UI.
pub fn shortcut(action: &str) -> anyhow::Result<()> {
    let keys: &[u16] = match action {
        "overview" => &[VK_LWIN, VK_TAB],
        "desktop" => &[VK_LWIN, VK_D],
        "leftDesk" => &[VK_LWIN, VK_CONTROL, VK_LEFT],
        "rightDesk" => &[VK_LWIN, VK_CONTROL, VK_RIGHT],
        "notices" => &[VK_LWIN, VK_N],
        "quick" => &[VK_LWIN, VK_A],
        "clip" => &[VK_LWIN, VK_V],
        "snip" => &[VK_LWIN, VK_SHIFT, VK_S],
        "audioOut" => &[VK_LWIN, VK_CONTROL, VK_V],
        "files" => &[VK_LWIN, VK_E],
        "input" => &[VK_LWIN, VK_SPACE],
        "start" => &[VK_CONTROL, VK_ESCAPE],
        _ => anyhow::bail!("지원하지 않는 작업입니다."),
    };
    let mut input = Vec::with_capacity(keys.len() * 2);
    for (index, key) in keys.iter().chain(keys.iter().rev()).enumerate() {
        let mut flags = if index >= keys.len() {
            KEYEVENTF_KEYUP
        } else {
            0
        };
        if matches!(*key, VK_LEFT | VK_RIGHT | VK_LWIN) {
            flags |= KEYEVENTF_EXTENDEDKEY;
        }
        input.push(INPUT {
            r#type: INPUT_KEYBOARD,
            Anonymous: INPUT_0 {
                ki: KEYBDINPUT {
                    wVk: *key,
                    dwFlags: flags,
                    ..Default::default()
                },
            },
        });
    }
    let count = input.len() as u32;
    anyhow::ensure!(
        unsafe { SendInput(count, input.as_ptr(), size_of::<INPUT>() as i32) } == count,
        "Windows에서 단축키를 실행하지 못했습니다."
    );
    Ok(())
}
