use serde_json::{Value, json};
use std::{
    ffi::c_void,
    ptr::{null, null_mut},
};
use windows::{
    Win32::{
        Devices::FunctionDiscovery::PKEY_Device_FriendlyName, Media::Audio::*, System::Com::*,
    },
    core::{BSTR, GUID, IUnknown, Interface, PWSTR},
};

fn take(ptr: PWSTR) -> String {
    unsafe {
        let text = ptr.to_string().unwrap_or_default();
        CoTaskMemFree(Some(ptr.0.cast()));
        text
    }
}

// PolicyConfig is an optional Windows desktop interface. Query its specific IID
// before using the endpoint setter. No registry edits or control-panel fallback.
#[repr(C)]
struct PolicyVtable {
    unknown: windows::core::IUnknown_Vtbl,
    format_and_period: [usize; 10],
    select: unsafe extern "system" fn(*mut c_void, *const u16, i32) -> i32,
}
fn select(device: &str) -> anyhow::Result<()> {
    let clsid = GUID::from_u128(0x870af99c_171d_4f9e_af0d_e63df40c2bc9);
    let iid = GUID::from_u128(0xf8679f50_850a_41cf_9c72_430f290290c8);
    let mut raw = null_mut();
    unsafe {
        let hr = windows_sys::Win32::System::Com::CoCreateInstance(
            (&raw const clsid).cast(),
            null_mut(),
            CLSCTX_ALL.0,
            (&raw const iid).cast(),
            &mut raw,
        );
        anyhow::ensure!(
            hr >= 0 && !raw.is_null(),
            "출력 전환을 지원하지 않는 환경입니다."
        );
        let owner = IUnknown::from_raw(raw);
        let method = (**raw.cast::<*const PolicyVtable>()).select;
        let name = crate::shell::wide(device);
        for role in [eConsole, eMultimedia] {
            anyhow::ensure!(
                method(owner.as_raw(), name.as_ptr(), role.0) >= 0,
                "출력 장치를 변경하지 못했습니다."
            );
        }
    }
    Ok(())
}

#[derive(Default)]
pub struct Mixer {
    outputs: Vec<String>,
    levels: Vec<ISimpleAudioVolume>,
}
impl Mixer {
    pub fn read(&mut self) -> windows::core::Result<Value> {
        self.outputs.clear();
        self.levels.clear();
        unsafe {
            let devices: IMMDeviceEnumerator =
                CoCreateInstance(&MMDeviceEnumerator, None, CLSCTX_ALL)?;
            let all = devices.EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE)?;
            let default = devices.GetDefaultAudioEndpoint(eRender, eMultimedia).ok();
            let current = default.as_ref().and_then(|d| d.GetId().ok()).map(take);
            let mut outputs = vec![];
            let mut apps = vec![];
            for i in 0..all.GetCount()? {
                let dev = all.Item(i)?;
                let id = take(dev.GetId()?);
                let name = dev
                    .OpenPropertyStore(STGM_READ)?
                    .GetValue(&PKEY_Device_FriendlyName)?;
                let name = BSTR::try_from(&name)?.to_string();
                outputs.push(json!({"name":name,"selected":current.as_ref()==Some(&id)}));
                self.outputs.push(id);
            }
            if let Some(dev) = default {
                let manager: IAudioSessionManager2 = dev.Activate(CLSCTX_ALL, None)?;
                let sessions = manager.GetSessionEnumerator()?;
                for i in 0..sessions.GetCount()?.min(64) {
                    let Ok(session) = sessions.GetSession(i) else {
                        continue;
                    };
                    if session.GetState().ok() == Some(AudioSessionStateExpired) {
                        continue;
                    }
                    let Ok(level) = session.cast::<ISimpleAudioVolume>() else {
                        continue;
                    };
                    let Ok(value) = level.GetMasterVolume() else {
                        continue;
                    };
                    let pid = session
                        .cast::<IAudioSessionControl2>()
                        .and_then(|c| c.GetProcessId())
                        .unwrap_or(0);
                    let name = crate::shell::process_path(pid)
                        .map(|path| crate::shell::label(&path))
                        .unwrap_or_else(|| "시스템 소리".into());
                    apps.push(json!({"name":name,"level":(value*100.).round() as u32}));
                    self.levels.push(level);
                }
            }
            Ok(json!({"outputs":outputs,"apps":apps}))
        }
    }

    pub fn change(&self, output: bool, index: usize, value: u8) -> anyhow::Result<()> {
        if output {
            select(
                self.outputs
                    .get(index)
                    .ok_or_else(|| anyhow::anyhow!("장치를 찾지 못했습니다."))?,
            )
        } else {
            let level = self
                .levels
                .get(index)
                .ok_or_else(|| anyhow::anyhow!("오디오 세션이 종료되었습니다."))?;
            unsafe {
                level.SetMasterVolume(value.min(100) as f32 / 100., null())?;
            }
            Ok(())
        }
    }
}
