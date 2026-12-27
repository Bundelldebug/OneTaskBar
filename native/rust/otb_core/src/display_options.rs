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
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct DockOptions {
    combine: i32,
    clock: i32,
    search: i32,
    desktops: i32,
    covered: i32,
    seconds: i32,
    strip: i32,
    edge_gap: i32,
    start_gap: i32,
    hover: i32,
    running: i32,
    badge: i32,
    charge: i32,
    middle: i32,
    wheel_windows: i32,
    wheel_volume: i32,
    logo: i32,
}

// Position zero in both gap selectors inherits the global pixel value.
// The remaining entries run from zero to forty in four-pixel steps.
fn gap(choice: i32, global: i32) -> i32 {
    match choice {
        1..=11 => (choice - 1) * 4,
        _ => global,
    }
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
        seconds: flag(local.seconds, global.seconds),
        strip: flag(local.strip, global.strip),
        edge_gap: gap(local.edge_gap, global.edge_gap),
        start_gap: gap(local.start_gap, global.start_gap),
        hover: flag(local.hover, global.hover),
        running: flag(local.running, global.running),
        badge: flag(local.badge, global.badge),
        charge: flag(local.charge, global.charge),
        middle: mode(local.middle, global.middle),
        wheel_windows: flag(local.wheel_windows, global.wheel_windows),
        wheel_volume: flag(local.wheel_volume, global.wheel_volume),
        logo: flag(local.logo, global.logo),
    }
}

#[test]
fn monitor_mouse_actions_and_logo() {
    let global = DockOptions {
        middle: 1,
        wheel_windows: 1,
        ..Default::default()
    };
    let local = DockOptions {
        middle: 3,
        wheel_windows: 2,
        wheel_volume: 1,
        logo: 1,
        ..Default::default()
    };
    let result = otb_display_options(global, local);
    assert_eq!((result.middle, result.wheel_windows, result.wheel_volume, result.logo), (2, 0, 1, 1));
    let invalid = DockOptions {
        middle: 4,
        wheel_windows: -1,
        wheel_volume: 3,
        logo: 9,
        ..Default::default()
    };
    assert_eq!(otb_display_options(global, invalid), global);
}

#[test]
fn overrides_follow_changes_to_unset_fields() {
    let global = DockOptions {
        combine: 1,
        clock: 0,
        search: 1,
        desktops: 0,
        covered: 0,
        ..Default::default()
    };
    let local = DockOptions {
        combine: 3,
        clock: 2,
        search: 2,
        desktops: 1,
        covered: 1,
        ..Default::default()
    };
    assert_eq!(
        otb_display_options(global, local),
        DockOptions {
            combine: 2,
            clock: 1,
            search: 0,
            desktops: 1,
            covered: 1,
            ..Default::default()
        }
    );
    let unset = DockOptions::default();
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

#[test]
fn display_feedback_switches_follow_or_override_each_global() {
    let global = DockOptions {
        hover: 1,
        running: 0,
        badge: 1,
        charge: 0,
        ..Default::default()
    };
    let local = DockOptions {
        hover: 2,
        running: 1,
        badge: 2,
        charge: 1,
        ..Default::default()
    };
    let applied = otb_display_options(global, local);
    assert_eq!(
        (
            applied.hover,
            applied.running,
            applied.badge,
            applied.charge
        ),
        (0, 1, 0, 1)
    );
    assert_eq!(otb_display_options(global, DockOptions::default()), global);
    assert_eq!(
        otb_display_options(
            global,
            DockOptions {
                hover: 3,
                charge: -1,
                ..Default::default()
            }
        ),
        global
    );
}

#[test]
fn gap_and_visibility_choices_are_independent() {
    let global = DockOptions {
        seconds: 1,
        edge_gap: 13,
        start_gap: 9,
        ..Default::default()
    };
    let local = DockOptions {
        seconds: 2,
        strip: 1,
        edge_gap: 1,
        start_gap: 11,
        ..Default::default()
    };
    let applied = otb_display_options(global, local);
    assert_eq!((applied.seconds, applied.strip), (0, 1));
    assert_eq!((applied.edge_gap, applied.start_gap), (0, 40));
    assert_eq!(otb_display_options(global, DockOptions::default()), global);
    assert_eq!(gap(12, 17), 17);
    assert_eq!(gap(4, 17), 12);
}
