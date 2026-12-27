//! The row of apps with their names: how wide each one is, and which apps are taken together when it gets tight.

use crate::ffi::slice;

/// Wider than this a name only leaves empty room behind it.
const WIDEST: f32 = 168.0;
/// Below this "together when full" starts taking the windows of an app together.
const READABLE: f32 = 104.0;
/// Below this no name is left to read.
const NARROWEST: f32 = 76.0;

pub const ALWAYS: i32 = 0;
pub const WHEN_FULL: i32 = 1;
pub const NEVER: i32 = 2;

/// The width of everything that carries a name, 0 when only icons fit. `together[i]`: app `i` is one button.
fn plan(windows: &[u32], room: f32, pitch: f32, mode: i32, together: &mut [bool]) -> f32 {
    together.iter_mut().for_each(|one| *one = true);
    if mode != WHEN_FULL && mode != NEVER {
        return 0.0;
    }
    let running = windows.iter().filter(|count| **count > 0).count();
    if running == 0 {
        return 0.0;
    }
    for (one, count) in together.iter_mut().zip(windows) {
        *one = *count < 2;
    }
    let left = room - pitch * (windows.len() - running) as f32;
    let width = |together: &[bool]| {
        let named: u32 = windows.iter().zip(together).filter(|(count, _)| **count > 0).map(|(count, one)| if *one { 1 } else { *count }).sum();
        (left / named as f32).min(WIDEST).floor()
    };
    if mode == NEVER {
        // What no longer fits goes behind the "more" key.
        return width(together).max(NARROWEST);
    }
    // The app with the most windows first; of two alike, the later one.
    while width(together) < READABLE {
        let most = (0..windows.len()).filter(|at| !together[*at]).max_by_key(|at| windows[*at]);
        match most {
            Some(at) => together[at] = true,
            None => break,
        }
    }
    let found = width(together);
    if found >= NARROWEST {
        found
    } else {
        0.0
    }
}

/// # Safety
/// `windows` and `together` hold `count` items.
#[no_mangle]
pub unsafe extern "C" fn otb_row_plan(windows: *const u32, count: usize, room: f32, pitch: f32, mode: i32, together: *mut bool) -> f32 {
    if together.is_null() || count == 0 {
        return 0.0;
    }
    plan(slice(windows, count), room, pitch, mode, core::slice::from_raw_parts_mut(together, count))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn run(windows: &[u32], room: f32, mode: i32) -> (f32, Vec<bool>) {
        let mut together = vec![false; windows.len()];
        let width = plan(windows, room, 46.0, mode, &mut together);
        (width, together)
    }

    #[test]
    fn icons_only() {
        assert_eq!(run(&[1, 3], 2000.0, ALWAYS), (0.0, vec![true, true]));
        assert_eq!(run(&[0, 0], 2000.0, NEVER).0, 0.0);
    }

    #[test]
    fn every_window_has_its_name_while_there_is_room() {
        assert_eq!(run(&[0, 3, 1], 2000.0, WHEN_FULL), (WIDEST, vec![true, false, true]));
    }

    #[test]
    fn the_largest_app_goes_together_first() {
        // 46 for the closed app; six names in 554 are 92 each, too narrow.
        let (width, together) = run(&[0, 4, 2], 600.0, WHEN_FULL);
        assert_eq!(together, vec![true, true, false]);
        assert_eq!(width, WIDEST);
    }

    #[test]
    fn names_go_when_even_one_button_each_is_too_much() {
        let (width, together) = run(&[1; 12], 700.0, WHEN_FULL);
        assert_eq!(width, 0.0);
        assert!(together.iter().all(|one| *one));
    }

    #[test]
    fn never_together_stays_apart() {
        let (width, together) = run(&[5, 5], 300.0, NEVER);
        assert_eq!((width, together), (NARROWEST, vec![false, false]));
    }
}
