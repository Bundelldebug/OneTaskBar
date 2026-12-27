//! Page through cards of different heights without splitting a destination card.
#[repr(C)]
pub struct Row {
    top: f32,
    bottom: f32,
}

fn page(rows: &[Row], current: i32, height: f32, forward: bool) -> i32 {
    if rows.is_empty() {
        return -1;
    }
    let last = rows.len() - 1;
    let index = current as usize;
    if index > last {
        return if forward { 0 } else { last as i32 };
    }
    if forward {
        let limit = rows[index].top + height;
        let mut next = (index + 1).min(last);
        while next < last && rows[next + 1].bottom <= limit {
            next += 1;
        }
        next as i32
    } else {
        let limit = rows[index].bottom - height;
        let mut next = index.saturating_sub(1);
        while next > 0 && rows[next - 1].top >= limit {
            next -= 1;
        }
        next as i32
    }
}

/// # Safety
/// The panel supplies count pairs of list coordinates for this call.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_page(
    rows: *const Row,
    count: usize,
    current: i32,
    height: f32,
    forward: bool,
) -> i32 {
    if rows.is_null() || count > 200 {
        return -1;
    }
    page(
        std::slice::from_raw_parts(rows, count),
        current,
        height,
        forward,
    )
}

#[test]
fn page_respects_mixed_sizes_and_edges() {
    let rows = [(0., 70.), (79., 190.), (199., 260.), (269., 350.)]
        .map(|(top, bottom)| Row { top, bottom });
    assert_eq!(page(&[], -1, 260., true), -1);
    assert_eq!(page(&rows, -1, 260., false), 3);
    assert_eq!(page(&rows, -1, 260., true), 0);
    assert_eq!(page(&rows, 0, 260., true), 2);
    assert_eq!(page(&rows, 2, 260., false), 0);
    assert_eq!(page(&rows, 0, 10., true), 1);
    assert_eq!(page(&rows, 3, 260., true), 3);
    assert_eq!(page(&rows, 0, 260., false), 0);
}
