//! The keyboard in the app's menus: which row a key goes to.

const UP: u32 = 0x26;
const DOWN: u32 = 0x28;
const LEFT: u32 = 0x25;
const RIGHT: u32 = 0x27;
const HOME: u32 = 0x24;
const END: u32 = 0x23;

/// The next row that can be chosen from `from`, going round at the ends.
fn step(usable: &[u8], from: i32, by: i32) -> i32 {
    let count = usable.len() as i32;
    let mut at = from;
    for _ in 0..count {
        at = (at + by).rem_euclid(count);
        if usable[at as usize] != 0 {
            return at;
        }
    }
    -1
}

/// `tiles`: the power menu's first four rows are two columns of two, with the others below them.
fn next(usable: &[u8], row: i32, key: u32, tiles: bool) -> i32 {
    let count = usable.len() as i32;
    let forward = key == DOWN || key == RIGHT;
    let by = if forward { 1 } else { -1 };
    // With nothing chosen the first key takes the first row, or the last one going up.
    let from = if row < 0 { if forward { -1 } else { 0 } } else { row };
    match key {
        HOME => step(usable, -1, 1),
        END => step(usable, 0, -1),
        LEFT | RIGHT if tiles => step(usable, from, by),
        UP | DOWN if tiles && row >= 0 && count >= 4 => {
            let to = match (key, row) {
                (DOWN, 0 | 1) => row + 2,
                (DOWN, 2 | 3) => if count > 4 { 4 } else { row - 2 },
                (UP, 0 | 1) => if count > 4 { count - 1 } else { row + 2 },
                (UP, 2 | 3) => row - 2,
                (UP, 4) => 2,
                _ => return step(usable, row, by),
            };
            if usable[to as usize] != 0 { to } else { step(usable, row, by) }
        }
        UP | DOWN => step(usable, from, by),
        _ => -1,
    }
}

/// The row a key chooses, or -1 when it chooses none. `usable` has a byte for each row: 0 for a line or a disabled one.
///
/// # Safety
/// `usable` holds `count` bytes.
#[no_mangle]
pub unsafe extern "C" fn otb_menu_key(usable: *const u8, count: usize, row: i32, key: u32, tiles: bool) -> i32 {
    let usable = crate::ffi::slice(usable, count);
    if usable.is_empty() || row >= usable.len() as i32 { -1 } else { next(usable, row, key, tiles) }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lists() {
        let rows = [1, 0, 0, 1, 1];
        assert_eq!(next(&rows, -1, DOWN, false), 0);
        assert_eq!(next(&rows, 0, DOWN, false), 3);
        assert_eq!(next(&rows, 4, DOWN, false), 0);
        assert_eq!(next(&rows, 0, UP, false), 4);
        assert_eq!(next(&rows, -1, UP, false), 4);
        assert_eq!((next(&rows, 3, HOME, false), next(&rows, 0, END, false)), (0, 4));
        assert_eq!(next(&[0, 0], -1, DOWN, false), -1);
        assert_eq!(next(&rows, 0, u32::from(b'A'), false), -1);
    }

    #[test]
    fn power_menu() {
        let rows = [1; 6];
        assert_eq!(next(&rows, 0, RIGHT, true), 1);
        assert_eq!(next(&rows, 1, DOWN, true), 3);
        assert_eq!(next(&rows, 3, DOWN, true), 4);
        assert_eq!(next(&rows, 4, UP, true), 2);
        assert_eq!(next(&rows, 0, UP, true), 5);
        assert_eq!(next(&[1; 4], 0, UP, true), 2);
    }
}
