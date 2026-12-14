use std::ptr::null_mut;
use windows::{
    Win32::System::{Com::*, Wmi::*},
    core::{BSTR, VARIANT, w},
};
use windows_sys::Win32::{Devices::Display::*, Foundation::POINT, Graphics::Gdi::*};

fn panel(set: Option<u8>) -> anyhow::Result<u8> {
    unsafe {
        let locator: IWbemLocator = CoCreateInstance(&WbemLocator, None, CLSCTX_INPROC_SERVER)?;
        let empty = BSTR::new();
        let services = locator.ConnectServer(
            &BSTR::from(r"ROOT\WMI"),
            &empty,
            &empty,
            &empty,
            0,
            &empty,
            None,
        )?;
        let get = |query: &str| -> anyhow::Result<IWbemClassObject> {
            let rows = services.ExecQuery(
                &BSTR::from("WQL"),
                &BSTR::from(query),
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                None,
            )?;
            let mut result = [None];
            let mut count = 0;
            rows.Next(1500, &mut result, &mut count).ok()?;
            result[0]
                .take()
                .ok_or_else(|| anyhow::anyhow!("no active panel"))
        };
        let mut value = VARIANT::default();
        get("SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=True")?.Get(
            w!("CurrentBrightness"),
            0,
            &mut value,
            None,
            None,
        )?;
        let current = u32::try_from(&value)?.min(100) as u8;
        let Some(level) = set else { return Ok(current) };
        let mut path = VARIANT::default();
        get("SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=True")?.Get(
            w!("__PATH"),
            0,
            &mut path,
            None,
            None,
        )?;
        let mut class = None;
        services.GetObject(
            &BSTR::from("WmiMonitorBrightnessMethods"),
            WBEM_GENERIC_FLAG_TYPE(0),
            None,
            Some(&mut class),
            None,
        )?;
        let mut signature = None;
        class
            .ok_or_else(|| anyhow::anyhow!("no class"))?
            .GetMethod(w!("WmiSetBrightness"), 0, &mut signature, null_mut())?;
        let args = signature
            .ok_or_else(|| anyhow::anyhow!("no parameters"))?
            .SpawnInstance(0)?;
        args.Put(w!("Timeout"), 0, &VARIANT::from(0i32), 0)?;
        args.Put(w!("Brightness"), 0, &VARIANT::from(level), 0)?;
        services.ExecMethod(
            &BSTR::try_from(&path)?,
            &BSTR::from("WmiSetBrightness"),
            WBEM_GENERIC_FLAG_TYPE(0),
            None,
            &args,
            None,
            None,
        )?;
        Ok(level)
    }
}

fn external(set: Option<u8>) -> Option<u8> {
    unsafe {
        let monitor = MonitorFromPoint(POINT::default(), MONITOR_DEFAULTTOPRIMARY);
        let mut count = 0;
        if GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &mut count) == 0 || count != 1 {
            return None;
        }
        let mut device = PHYSICAL_MONITOR::default();
        if GetPhysicalMonitorsFromHMONITOR(monitor, 1, &mut device) == 0 {
            return None;
        }
        let (mut min, mut max, mut current) = (0, 0, 0);
        let h = device.hPhysicalMonitor;
        let result = if GetMonitorBrightness(h, &mut min, &mut current, &mut max) == 0 || max <= min
        {
            None
        } else if let Some(p) = set {
            let target = min + ((max - min) as u64 * p as u64 / 100) as u32;
            (SetMonitorBrightness(h, target) != 0).then_some(p)
        } else {
            Some(((current.clamp(min, max) - min) as u64 * 100 / (max - min) as u64) as u8)
        };
        DestroyPhysicalMonitor(h);
        result
    }
}

#[derive(Clone, Copy)]
pub enum Display {
    Internal,
    External,
}
impl Display {
    pub fn probe() -> Option<(Self, u8)> {
        panel(None)
            .ok()
            .map(|p| (Self::Internal, p))
            .or_else(|| external(None).map(|p| (Self::External, p)))
    }
    pub fn set(self, p: u8) -> Option<u8> {
        match self {
            Self::Internal => panel(Some(p)).ok(),
            Self::External => external(Some(p)),
        }
    }
}
