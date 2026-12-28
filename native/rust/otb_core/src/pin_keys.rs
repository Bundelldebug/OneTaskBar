//! Focused image pins only. Keep a handle visible for oversized pictures.
use windows::Win32::Foundation::RECT;

pub enum Action {
    Move(i32, i32),
    Center,
    Zoom(i32),
    Opacity(i32),
}

pub fn action(key: usize, shift: bool) -> Option<Action> {
    let step = if shift { 10 } else { 1 };
    Some(match key {
        0x25 => Action::Move(-step, 0),
        0x26 => Action::Move(0, -step),
        0x27 => Action::Move(step, 0),
        0x28 => Action::Move(0, step),
        0x43 => Action::Center,
        0x6b | 0xbb => Action::Zoom(1),
        0x6d | 0xbd => Action::Zoom(-1),
        0x21 => Action::Opacity(1),
        0x22 => Action::Opacity(-1),
        _ => return None,
    })
}

pub fn position(rect: RECT, work: RECT, delta: Option<(i32, i32)>) -> (i32, i32) {
    let width = rect.right - rect.left;
    let height = rect.bottom - rect.top;
    let Some((dx, dy)) = delta else {
        return (
            work.left + (work.right - work.left - width) / 2,
            work.top + (work.bottom - work.top - height) / 2,
        );
    };
    let axis = |start: i32, size: i32, low: i32, high: i32, step: i32| {
        let grip = 32.min(size).min(high - low);
        (start + step).clamp(low - size + grip, high - grip)
    };
    (
        axis(rect.left, width, work.left, work.right, dx),
        axis(rect.top, height, work.top, work.bottom, dy),
    )
}

#[test]
fn signed_coordinates_and_large_images() {
    let work = RECT {
        left: -1920,
        top: 40,
        right: 0,
        bottom: 1080,
    };
    let pin = RECT {
        left: -1920,
        top: 40,
        right: -1320,
        bottom: 440,
    };
    assert_eq!(position(pin, work, None), (-1260, 360));
    assert_eq!(position(pin, work, Some((1, -10))), (-1919, 30));
    assert_eq!(position(pin, work, Some((-5000, 5000))), (-2488, 1048));
    assert_eq!(
        position(RECT { right: 480, ..pin }, work, None),
        (-2160, 360)
    );
    assert!(matches!(action(0x27, true), Some(Action::Move(10, 0))));
    assert!(matches!(action(0x25, false), Some(Action::Move(-1, 0))));
    assert!(matches!(action(0x6b, false), Some(Action::Zoom(1))));
    assert!(matches!(action(0x22, false), Some(Action::Opacity(-1))));
    assert!(action(0x41, false).is_none());
}
