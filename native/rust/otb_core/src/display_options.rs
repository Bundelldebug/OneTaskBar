//! Per-output dock settings. An absent option follows its global counterpart.
//! Use the monitor interface path where available, since DISPLAY numbers can change.
use crate::ffi::{filled, slice, OtbText};
use windows::core::PCWSTR;
use windows::Win32::Graphics::Gdi::{EnumDisplayDevicesW, DISPLAY_DEVICEW};
use windows::Win32::UI::WindowsAndMessaging::EDD_GET_DEVICE_INTERFACE_NAME;

#[no_mangle]
pub unsafe extern "C" fn otb_display_key(name: *const u16, len: usize) -> OtbText {
    let name = slice(name, len);
    if name.is_empty() {
        return OtbText::EMPTY;
    }
    let mut device = DISPLAY_DEVICEW {
        cb: std::mem::size_of::<DISPLAY_DEVICEW>() as u32,
        ..Default::default()
    };
    let wide = crate::ffi::terminated(name);
    if EnumDisplayDevicesW(
        PCWSTR(wide.as_ptr()),
        0,
        &mut device,
        EDD_GET_DEVICE_INTERFACE_NAME,
    )
    .as_bool()
    {
        let path = filled(&device.DeviceID);
        if !path.is_empty() {
            return path.to_ascii_lowercase().into();
        }
    }
    String::from_utf16_lossy(name).to_ascii_lowercase().into()
}

// Value zero means "follow global". Boolean choices are show/on then hide/off.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct DockOptions {
    combine: i32,
    clock: i32,
    search: i32,
    desktops: i32,
    covered: i32,
}

#[no_mangle]
pub extern "C" fn otb_display_options(global: DockOptions, local: DockOptions) -> DockOptions {
    let mode = |choice: i32, base: i32| {
        if (1..=3).contains(&choice) {
            choice - 1
        } else {
            base
        }
    };
    let flag = |choice: i32, base: i32| match choice {
        1 => 1,
        2 => 0,
        _ => base,
    };
    DockOptions {
        combine: mode(local.combine, global.combine),
        clock: mode(local.clock, global.clock),
        search: flag(local.search, global.search),
        desktops: flag(local.desktops, global.desktops),
        covered: flag(local.covered, global.covered),
    }
}

#[test]
fn overrides_follow_changes_to_unset_fields() {
    let global = DockOptions {
        combine: 1,
        clock: 0,
        search: 1,
        desktops: 0,
        covered: 0,
    };
    let local = DockOptions {
        combine: 3,
        clock: 2,
        search: 2,
        desktops: 1,
        covered: 1,
    };
    assert_eq!(
        otb_display_options(global, local),
        DockOptions {
            combine: 2,
            clock: 1,
            search: 0,
            desktops: 1,
            covered: 1
        }
    );
    let unset = DockOptions {
        combine: 0,
        clock: 0,
        search: 0,
        desktops: 0,
        covered: 0,
    };
    assert_eq!(otb_display_options(global, unset), global);
    assert_eq!(otb_display_options(local, unset), local);
    assert_eq!(
        otb_display_options(
            global,
            DockOptions {
                combine: 4,
                clock: -1,
                covered: 3,
                ..unset
            }
        ),
        global
    );
}
