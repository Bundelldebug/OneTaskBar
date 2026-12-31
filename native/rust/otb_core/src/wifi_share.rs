//! "와이파이 공유": the network this PC is on as a QR code, with its password, for a phone to join by its camera.
//! Windows gives a user the password of a network the user joined; nothing leaves the PC.

use crate::ffi::terminated;
use std::sync::Mutex;
use std::time::{Duration, Instant};
use windows::core::{PCWSTR, PWSTR};
use windows::Win32::Foundation::HANDLE;
use windows::Win32::NetworkManagement::WiFi::{
    wlan_interface_state_connected, wlan_intf_opcode_current_connection, WlanCloseHandle, WlanEnumInterfaces, WlanFreeMemory, WlanGetProfile, WlanOpenHandle, WlanQueryInterface,
    WLAN_CONNECTION_ATTRIBUTES, WLAN_INTERFACE_INFO_LIST, WLAN_PROFILE_GET_PLAINTEXT_KEY,
};

#[derive(Clone, PartialEq, Debug)]
pub enum Reply {
    /// The code's text, and what the card says.
    Code { text: String, words: String },
    /// A company's network: joined by a person's account, not by a password.
    Account,
    None,
}

pub fn asked(text: &str) -> bool {
    ["와이파이 공유", "와이파이 qr", "와이파이 비밀번호", "wifi 공유", "wifi 비밀번호", "wi-fi 공유", "wi-fi 비밀번호", "share wifi", "share wi-fi", "wifi password", "wi-fi password", "wifi qr", "wi-fi 共有", "wifi 共有", "wi-fi パスワード", "wifi 密码", "分享 wifi"].contains(&text)
}

/// The text of an element of the profile, as it is written there.
fn part(xml: &str, name: &str) -> Option<String> {
    let start = xml.find(&format!("<{name}>"))? + name.len() + 2;
    let end = xml[start..].find(&format!("</{name}>"))? + start;
    Some(xml[start..end].replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&apos;", "'").replace("&amp;", "&"))
}

fn escaped(text: &str) -> String {
    text.chars().flat_map(|c| if "\\;,:\"".contains(c) { vec!['\\', c] } else { vec![c] }).collect()
}

fn reply(xml: &str) -> Reply {
    // The first name is the profile's; the network's own stands inside SSID.
    let Some(name) = xml.find("<SSID>").and_then(|at| part(&xml[at..], "name")) else { return Reply::None };
    if part(xml, "useOneX").as_deref() == Some("true") {
        return Reply::Account;
    }
    let hidden = if part(xml, "nonBroadcast").as_deref() == Some("true") { "H:true;" } else { "" };
    let kind = part(xml, "authentication").unwrap_or_default();
    if kind == "open" && part(xml, "keyMaterial").is_none() || kind == "OWE" {
        return Reply::Code { text: format!("WIFI:T:nopass;S:{};{hidden};", escaped(&name)), words: name };
    }
    let Some(key) = part(xml, "keyMaterial").filter(|_| part(xml, "protected").as_deref() != Some("true")) else { return Reply::None };
    let kind = if kind == "open" || kind == "shared" { "WEP" } else { "WPA" };
    Reply::Code { text: format!("WIFI:T:{kind};S:{};P:{};{hidden};", escaped(&name), escaped(&key)), words: format!("{name}\n{key}") }
}

unsafe fn profile(client: HANDLE) -> Option<String> {
    let mut list: *mut WLAN_INTERFACE_INFO_LIST = core::ptr::null_mut();
    if WlanEnumInterfaces(client, None, &mut list) != 0 || list.is_null() {
        return None;
    }
    let cards = core::slice::from_raw_parts((*list).InterfaceInfo.as_ptr(), (*list).dwNumberOfItems as usize);
    let connected = cards.iter().find(|card| card.isState == wlan_interface_state_connected).map(|card| card.InterfaceGuid);
    WlanFreeMemory(list as *const _);
    let card = connected?;
    let (mut size, mut found) = (0u32, core::ptr::null_mut());
    if WlanQueryInterface(client, &card, wlan_intf_opcode_current_connection, None, &mut size, &mut found, None) != 0 || found.is_null() {
        return None;
    }
    let name = terminated(&(*(found as *const WLAN_CONNECTION_ATTRIBUTES)).strProfileName);
    WlanFreeMemory(found);
    let (mut xml, mut flags) = (PWSTR::null(), WLAN_PROFILE_GET_PLAINTEXT_KEY);
    if WlanGetProfile(client, &card, PCWSTR(name.as_ptr()), None, &mut xml, Some(&mut flags), None) != 0 || xml.is_null() {
        return None;
    }
    let text = xml.to_string().ok();
    WlanFreeMemory(xml.0 as *const _);
    text
}

/// Read again after some seconds: the search asks with every key. The password is not kept longer than that.
pub fn read() -> Reply {
    static LAST: Mutex<Option<(Instant, Reply)>> = Mutex::new(None);
    let mut last = LAST.lock().unwrap_or_else(|broken| broken.into_inner());
    if let Some((at, reply)) = last.as_mut() {
        if at.elapsed() < Duration::from_secs(5) {
            return reply.clone();
        }
        if let Reply::Code { text, words } = reply {
            unsafe {
                text.as_bytes_mut().fill(0);
                words.as_bytes_mut().fill(0);
            }
        }
        *last = None;
    }
    let mut client = HANDLE::default();
    let mut version = 0;
    let made = unsafe {
        if WlanOpenHandle(2, None, &mut version, &mut client) != 0 {
            Reply::None
        } else {
            let xml = profile(client);
            WlanCloseHandle(client, None);
            xml.map_or(Reply::None, |xml| reply(&xml))
        }
    };
    *last = Some((Instant::now(), made.clone()));
    made
}

#[cfg(test)]
mod tests {
    use super::*;

    fn xml(name: &str, kind: &str, key: &str, account: bool) -> String {
        format!("<WLANProfile><name>profile</name><SSIDConfig><SSID><hex>00</hex><name>{name}</name></SSID></SSIDConfig><MSM><security><authEncryption><authentication>{kind}</authentication><encryption>AES</encryption><useOneX>{account}</useOneX></authEncryption>{key}</security></MSM></WLANProfile>")
    }

    /// Tells only which kind of answer this PC gives.
    #[test]
    #[ignore]
    fn this_pc() {
        match read() {
            Reply::Code { text, .. } => println!("a code of {} letters, fits: {}", text.len(), crate::qr::make(&text).is_some()),
            other => println!("{other:?}"),
        }
    }

    #[test]
    fn codes() {
        let key = "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>a;b&amp;c</keyMaterial></sharedKey>";
        assert_eq!(reply(&xml("Home:5", "WPA2PSK", key, false)), Reply::Code { text: "WIFI:T:WPA;S:Home\\:5;P:a\\;b&c;;".into(), words: "Home:5\na;b&c".into() });
        assert_eq!(reply(&xml("Cafe", "open", "", false)), Reply::Code { text: "WIFI:T:nopass;S:Cafe;;".into(), words: "Cafe".into() });
        assert_eq!(reply(&xml("Work", "WPA2", "", true)), Reply::Account);
        assert_eq!(reply(&xml("Home", "WPA3SAE", &key.replace("false", "true"), false)), Reply::None);
        assert!(asked("와이파이 공유") && !asked("와이파이"));
    }
}
