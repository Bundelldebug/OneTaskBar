use serde_json::{Value, json};
use std::{
    collections::HashSet,
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
        mpsc,
    },
    thread,
    time::Duration,
};
use windows::{
    Devices::{
        Bluetooth::{BluetoothDevice, BluetoothLEDevice},
        Enumeration::*,
        WiFi::*,
    },
    Foundation::{Collections::IIterable, IPropertyValue},
    Networking::Connectivity::{
        NetworkAuthenticationType as Auth, NetworkEncryptionType as Encryption,
    },
    Security::Credentials::PasswordCredential,
    Win32::System::WinRT::{RO_INIT_MULTITHREADED, RoInitialize, RoUninitialize},
    core::{HSTRING, Interface},
};

enum Operation {
    Wifi(windows::Foundation::IAsyncOperation<WiFiAccessStatus>),
    Join(u64, String),
    Leave(u64),
    Devices,
    Pair(u64, bool),
}
type Reply = Arc<dyn Fn(Value) + Send + Sync>;
pub struct Wireless {
    tx: Option<mpsc::Sender<Operation>>,
    reply: Reply,
    prompting: Arc<AtomicBool>,
}
impl Wireless {
    pub fn new(send: impl Fn(Value) + Send + Sync + 'static, prompting: Arc<AtomicBool>) -> Self {
        Self {
            tx: None,
            reply: Arc::new(send),
            prompting,
        }
    }
    pub fn submit(&mut self, v: &Value) {
        let wifi = v["kind"] == "wifi";
        let id = v["id"].as_u64().unwrap_or_default();
        let key = if wifi { "wifi" } else { "bluetooth" };
        if self.prompting.load(Ordering::Acquire) {
            (self.reply)(json!({"kind":key,"error":"권한 요청을 마친 후 다시 시도하세요."}));
            return;
        }
        let op = match (wifi, v["op"].as_str().unwrap_or_default()) {
            (true, "scan") => {
                // The access request must originate on the foreground UI thread.
                let Ok(access) = WiFiAdapter::RequestAccessAsync() else {
                    (self.reply)(
                        json!({"kind":key,"error":"Wi-Fi 접근에 필요한 권한을 요청하지 못했습니다."}),
                    );
                    return;
                };
                self.prompting.store(true, Ordering::Release);
                Operation::Wifi(access)
            }
            (true, "join") => {
                Operation::Join(id, v["password"].as_str().unwrap_or_default().to_owned())
            }
            (true, "leave") => Operation::Leave(id),
            (false, "scan") => Operation::Devices,
            (false, "pair" | "unpair") => Operation::Pair(id, v["op"] == "pair"),
            _ => return,
        };
        if self.tx.is_none() {
            let (tx, rx) = mpsc::channel();
            self.tx = Some(tx);
            let reply = self.reply.clone();
            let prompting = self.prompting.clone();
            thread::spawn(move || run(rx, reply, prompting));
        }
        if let Some(tx) = &self.tx
            && tx.send(op).is_err()
        {
            self.prompting.store(false, Ordering::Release);
            self.tx = None;
            (self.reply)(json!({"kind":key,"error":"무선 장치 서비스를 다시 시도하세요."}));
        }
    }
}
fn run(input: mpsc::Receiver<Operation>, reply: Reply, prompting: Arc<AtomicBool>) {
    let init = unsafe { RoInitialize(RO_INIT_MULTITHREADED) }.is_ok();
    let mut list = WirelessList::default();
    loop {
        let op = match input.recv_timeout(Duration::from_secs(180)) {
            Ok(cmd) => cmd,
            Err(mpsc::RecvTimeoutError::Timeout) => {
                list.wifi.clear();
                list.bluetooth.clear();
                continue;
            }
            Err(_) => break,
        };
        let kind = if matches!(op, Operation::Devices | Operation::Pair(..)) {
            "bluetooth"
        } else {
            "wifi"
        };
        let result = match op {
            Operation::Wifi(access) => {
                let allowed = access.get().ok() == Some(WiFiAccessStatus::Allowed);
                prompting.store(false, Ordering::Release);
                if allowed {
                    list.networks(true)
                } else {
                    Ok(
                        json!({"error":"Wi-Fi 목록을 보려면 Windows의 위치 및 Wi-Fi 접근 권한이 필요합니다."}),
                    )
                }
            }
            Operation::Join(id, pass) => list.network_action(id, Some(pass)),
            Operation::Leave(id) => list.network_action(id, None),
            Operation::Devices => list.devices(),
            Operation::Pair(id, on) => {
                prompting.store(true, Ordering::Release);
                let paired = list.pair(id, on);
                prompting.store(false, Ordering::Release);
                if paired.unwrap_or(false) {
                    list.devices()
                } else {
                    Ok(
                        json!({"error":"페어링 변경에 실패했습니다. 장치를 확인한 후 다시 시도하세요."}),
                    )
                }
            }
        };
        let mut data = result
            .unwrap_or_else(|_| json!({"error":"장치와 권한을 확인하고 목록을 새로고침하세요."}));
        data["kind"] = json!(kind);
        reply(data);
    }
    drop(list);
    if init {
        unsafe {
            RoUninitialize();
        }
    }
}

#[derive(Default)]
struct WirelessList {
    serial: u64,
    wifi: Vec<(u64, WiFiAdapter, WiFiAvailableNetwork)>,
    bluetooth: Vec<(u64, DeviceInformation)>,
}
fn connected(adapter: &WiFiAdapter) -> windows::core::Result<HSTRING> {
    adapter
        .NetworkAdapter()?
        .GetConnectedProfileAsync()?
        .get()?
        .WlanConnectionProfileDetails()?
        .GetConnectedSsid()
}
fn security(auth: Auth, encryption: Encryption) -> (&'static str, bool) {
    match auth {
        Auth::Open80211 | Auth::None if encryption == Encryption::None => ("개방형", false),
        Auth::Owe => ("Enhanced Open", false),
        Auth::RsnaPsk => ("WPA2", true),
        Auth::Wpa3Sae => ("WPA3", true),
        Auth::WpaPsk => ("WPA", true),
        Auth::Wpa | Auth::Rsna | Auth::Wpa3Enterprise | Auth::Wpa3 => ("기업용", true),
        _ => ("보안", true),
    }
}
impl WirelessList {
    fn networks(&mut self, scan: bool) -> windows::core::Result<Value> {
        self.wifi.clear();
        let mut entries = Vec::new();
        let adapters = WiFiAdapter::FindAllAdaptersAsync()?.get()?;
        if adapters.Size()? == 0 {
            return Ok(json!({"error":"사용할 수 있는 Wi-Fi 어댑터가 없습니다."}));
        }
        for adapter in adapters {
            if scan {
                adapter.ScanAsync()?.get()?;
            }
            let current = connected(&adapter).unwrap_or_default();
            let mut seen = HashSet::new();
            let mut networks: Vec<_> = adapter
                .NetworkReport()?
                .AvailableNetworks()?
                .into_iter()
                .collect();
            networks.sort_by_key(|n| std::cmp::Reverse(n.SignalBars().unwrap_or(0)));
            for network in networks {
                let Ok(ssid) = network.Ssid() else {
                    continue;
                };
                let name = ssid.to_string_lossy();
                if name.is_empty() {
                    continue;
                }
                let settings = network.SecuritySettings()?;
                let (label, secure) = security(
                    settings.NetworkAuthenticationType()?,
                    settings.NetworkEncryptionType()?,
                );
                if !seen.insert((name.clone(), label)) {
                    continue;
                }
                let frequency = network.ChannelCenterFrequencyInKilohertz().unwrap_or(0) / 1000;
                self.serial += 1;
                entries.push(json!({"id":self.serial,"name":name,"connected":current==ssid,"bars":network.SignalBars().unwrap_or(0),"security":label,"secure":secure,"mhz":frequency}));
                self.wifi.push((self.serial, adapter.clone(), network));
            }
        }
        entries.sort_by_key(|n| n["connected"] != true);
        Ok(json!({"items":entries}))
    }
    fn network_action(
        &mut self,
        id: u64,
        password: Option<String>,
    ) -> windows::core::Result<Value> {
        let Some((_, adapter, network)) = self.wifi.iter().find(|(k, _, _)| *k == id) else {
            return Ok(json!({"error":"목록이 만료됐습니다. 새로고침 후 다시 선택하세요."}));
        };
        if let Some(pass) = password {
            let mode = WiFiReconnectionKind::Manual;
            let result = if pass.is_empty() {
                adapter.ConnectAsync(network, mode)?.get()?
            } else {
                let cred = PasswordCredential::new()?;
                cred.SetPassword(&HSTRING::from(pass))?;
                adapter
                    .ConnectWithPasswordCredentialAsync(network, mode, &cred)?
                    .get()?
            };
            match result.ConnectionStatus()? {
                WiFiConnectionStatus::Success => {}
                WiFiConnectionStatus::InvalidCredential => {
                    return Ok(json!({"error":"암호를 확인한 후 다시 연결하세요."}));
                }
                _ => {
                    return Ok(
                        json!({"error":"연결하지 못했습니다. 신호와 네트워크 인증 방식을 확인하세요."}),
                    );
                }
            }
        } else if connected(adapter)? == network.Ssid()? {
            adapter.Disconnect()?;
        }
        self.networks(false)
    }
    fn devices(&mut self) -> windows::core::Result<Value> {
        self.bluetooth.clear();
        let prop = HSTRING::from("System.Devices.Aep.IsConnected");
        let properties = IIterable::<HSTRING>::try_from(vec![prop.clone()])?;
        let mut items = Vec::new();
        let mut seen = HashSet::new();
        // Start classic and LE queries together so radio timeouts don't add up.
        let mut queries = Vec::new();
        for paired in [true, false] {
            for (le, selector) in [
                (
                    false,
                    BluetoothDevice::GetDeviceSelectorFromPairingState(paired)?,
                ),
                (
                    true,
                    BluetoothLEDevice::GetDeviceSelectorFromPairingState(paired)?,
                ),
            ] {
                if let Ok(query) =
                    DeviceInformation::FindAllAsyncWithKindAqsFilterAndAdditionalProperties(
                        &selector,
                        &properties,
                        DeviceInformationKind::AssociationEndpoint,
                    )
                {
                    queries.push((le, paired, query));
                }
            }
        }
        let mut success = false;
        for (le, paired, query) in queries {
            let Ok(found) = query.get() else {
                continue;
            };
            success = true;
            for device in found {
                let name = device.Name().unwrap_or_default().to_string_lossy();
                if name.is_empty() || !seen.insert(device.Id()?.to_string_lossy()) {
                    continue;
                }
                let Ok(pairing) = device.Pairing() else {
                    continue;
                };
                let connected = device
                    .Properties()
                    .and_then(|p| p.Lookup(&prop))
                    .and_then(|p| p.cast::<IPropertyValue>())
                    .and_then(|p| p.GetBoolean())
                    .unwrap_or(false);
                self.serial += 1;
                items.push(json!({"id":self.serial,"name":name,"le":le,"paired":pairing.IsPaired().unwrap_or(paired),"connected":connected,"canPair":pairing.CanPair().unwrap_or(false)}));
                self.bluetooth.push((self.serial, device));
            }
        }
        if !success {
            return Ok(
                json!({"error":"Bluetooth 장치를 검색할 수 없습니다. 장치 권한과 전원 상태를 확인하세요."}),
            );
        }
        items.sort_by_key(|n| (n["connected"] != true, n["paired"] != true));
        Ok(json!({"items":items}))
    }
    fn pair(&self, id: u64, add: bool) -> windows::core::Result<bool> {
        let Some((_, dev)) = self.bluetooth.iter().find(|(k, _)| *k == id) else {
            return Ok(false);
        };
        let pairing = dev.Pairing()?;
        if add {
            Ok(matches!(
                pairing.PairAsync()?.get()?.Status()?,
                DevicePairingResultStatus::Paired | DevicePairingResultStatus::AlreadyPaired
            ))
        } else {
            Ok(matches!(
                pairing.UnpairAsync()?.get()?.Status()?,
                DeviceUnpairingResultStatus::Unpaired
                    | DeviceUnpairingResultStatus::AlreadyUnpaired
            ))
        }
    }
}
#[test]
fn security_labels_do_not_mistake_encrypted_for_open() {
    assert_eq!(
        security(Auth::Open80211, Encryption::None),
        ("개방형", false)
    );
    assert!(security(Auth::Open80211, Encryption::Wep).1);
    assert_eq!(security(Auth::Wpa3Sae, Encryption::Ccmp), ("WPA3", true));
}
