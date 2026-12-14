use serde_json::{Value, json};
use std::ptr::{null, null_mut};
use windows::Devices::Radios::{Radio, RadioAccessStatus, RadioKind, RadioState};
use windows_sys::{
    Win32::{Foundation::LocalFree, System::Power::*},
    core::GUID,
};

pub fn radios(change: Option<(RadioKind, bool)>) -> anyhow::Result<Value> {
    let mut result = json!({"wifi":null,"bluetooth":null});
    let mut applied = false;
    for radio in Radio::GetRadiosAsync()?.get()? {
        let kind = radio.Kind()?;
        let key = match kind {
            RadioKind::WiFi => "wifi",
            RadioKind::Bluetooth => "bluetooth",
            _ => continue,
        };
        if !result[key].is_null() {
            continue;
        }
        let state = radio.State()?;
        if state != RadioState::On && state != RadioState::Off {
            continue;
        }
        if let Some((wanted, on)) = change
            && wanted == kind
        {
            let next = if on { RadioState::On } else { RadioState::Off };
            anyhow::ensure!(
                radio.SetStateAsync(next)?.get()? == RadioAccessStatus::Allowed,
                "무선 장치 변경이 허용되지 않았습니다."
            );
            applied = true;
            result[key] = json!(on);
            continue;
        }
        result[key] = json!(state == RadioState::On);
    }
    anyhow::ensure!(
        change.is_none() || applied,
        "사용 가능한 무선 장치가 없습니다."
    );
    Ok(result)
}

#[derive(Default)]
pub struct Plans(Vec<GUID>);
impl Plans {
    pub fn read(&mut self) -> Value {
        self.0.clear();
        let mut rows = vec![];
        unsafe {
            let mut active = null_mut();
            if PowerGetActiveScheme(null_mut(), &mut active) != 0 || active.is_null() {
                return json!([]);
            }
            let current = *active;
            LocalFree(active.cast());
            for index in 0..64 {
                let mut guid = GUID::from_u128(0);
                let mut bytes = 16;
                if PowerEnumerate(
                    null_mut(),
                    null(),
                    null(),
                    ACCESS_SCHEME,
                    index,
                    (&raw mut guid).cast(),
                    &mut bytes,
                ) != 0
                {
                    break;
                }
                let mut buf = [0u16; 256];
                let mut bytes = 512;
                if PowerReadFriendlyName(
                    null_mut(),
                    &guid,
                    null(),
                    null(),
                    buf.as_mut_ptr().cast(),
                    &mut bytes,
                ) != 0
                {
                    continue;
                }
                let name = String::from_utf16_lossy(
                    &buf[..buf.iter().position(|v| *v == 0).unwrap_or(256)],
                );
                let selected = current.data1 == guid.data1
                    && current.data2 == guid.data2
                    && current.data3 == guid.data3
                    && current.data4 == guid.data4;
                rows.push(json!({"name":name,"selected":selected}));
                self.0.push(guid);
            }
        }
        json!(rows)
    }
    pub fn apply(&self, index: usize) -> bool {
        self.0
            .get(index)
            .is_some_and(|id| unsafe { PowerSetActiveScheme(null_mut(), id) == 0 })
    }
}
