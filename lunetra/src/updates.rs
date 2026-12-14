use std::ptr::null_mut;
use windows::Win32::System::{
    Com::*,
    UpdateAgent::{ISystemInformation, SystemInformation},
};
use windows_sys::{Win32::System::Registry::*, w};

// On-demand only. Reuse the local Windows Update catalog and never initiate
// an online scan, download or installation from the desktop shell.
pub fn available() -> windows::core::Result<i32> {
    use windows::{
        Win32::{
            Foundation::VARIANT_FALSE,
            System::UpdateAgent::{IUpdateSession, UpdateSession, orcSucceeded},
        },
        core::BSTR,
    };
    unsafe {
        let session: IUpdateSession = CoCreateInstance(&UpdateSession, None, CLSCTX_INPROC_SERVER)?;
        let searcher = session.CreateUpdateSearcher()?;
        searcher.SetOnline(VARIANT_FALSE)?;
        let result = searcher.Search(&BSTR::from(
            "IsInstalled=0 and IsHidden=0 and Type='Software'",
        ))?;
        if result.ResultCode()? != orcSucceeded {
            return Err(windows::core::Error::from_hresult(
                windows::Win32::Foundation::E_FAIL,
            ));
        }
        result.Updates()?.Count()
    }
}

// WUA's installation state. Neither an online update scan nor a generic pending-reboot signal.
pub fn restart() -> Option<bool> {
    let wua = unsafe {
        CoCreateInstance::<_, ISystemInformation>(
            &SystemInformation,
            None,
            CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
        )
        .and_then(|system| system.RebootRequired())
        .ok()
        .map(|flag| flag.0 != 0)
    };
    let mut key = null_mut();
    let result = unsafe {
        RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            w!(
                "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired"
            ),
            0,
            KEY_READ | KEY_WOW64_64KEY,
            &mut key,
        )
    };
    if result == 0 {
        unsafe {
            RegCloseKey(key);
        }
    }
    combine(wua, result == 0)
}

fn combine(wua: Option<bool>, marker: bool) -> Option<bool> {
    if marker { Some(true) } else { wua }
}
#[test]
fn unknown_is_not_a_clean_bill_of_health() {
    assert_eq!(combine(None, false), None);
    assert_eq!(combine(Some(false), false), Some(false));
    assert_eq!(combine(Some(true), false), Some(true));
    assert_eq!(combine(Some(false), true), Some(true));
}
