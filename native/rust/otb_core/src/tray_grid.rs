//! Keep the usual tray layout where possible. On small displays, change
//! the number of columns before reducing the requested icon size.
#[repr(C)]
pub struct TrayGrid {
    columns: i32,
    zoom: f32,
}

#[no_mangle]
pub extern "C" fn otb_tray_grid(count: i32, zoom: f32, width: f32, height: f32) -> TrayGrid {
    let count = count.clamp(1, 65535);
    let preferred = ((count as f32).sqrt().ceil() as i32).min(5);
    let fit = |columns: i32| {
        let rows = (count + columns - 1) / columns;
        let x = width.max(1.0) / (48 * columns + 26) as f32;
        let y = height.max(1.0) / (48 * rows + 26) as f32;
        zoom.clamp(0.5, 1.3).min(x).min(y)
    };
    let mut best = TrayGrid {
        columns: preferred,
        zoom: fit(preferred),
    };
    if best.zoom < zoom {
        for columns in 1..=count.min(128) {
            let candidate = fit(columns);
            if candidate > best.zoom
                || (candidate == best.zoom
                    && (columns - preferred).abs() < (best.columns - preferred).abs())
            {
                best = TrayGrid {
                    columns,
                    zoom: candidate,
                };
            }
        }
    }
    best
}

#[no_mangle]
pub extern "C" fn otb_tray_hit(count: i32, columns: i32, zoom: f32, x: f32, y: f32) -> i32 {
    if columns <= 0 || count <= 0 || !zoom.is_finite() || zoom <= 0.0 {
        return -1;
    }
    let cell = |v: f32| ((v - 12.0 * zoom) / (48.0 * zoom)).floor();
    let (col, row) = (cell(x), cell(y));
    if !(0.0..columns as f32).contains(&col) || !(0.0..count as f32).contains(&row) {
        return -1;
    }
    let index = row as i64 * i64::from(columns) + col as i64;
    if index < i64::from(count) {
        index as i32
    } else {
        -1
    }
}

#[test]
fn tray_keeps_size_before_shrinking() {
    let normal = otb_tray_grid(17, 1.3, 900.0, 700.0);
    assert_eq!((normal.columns, normal.zoom), (5, 1.3));
    let wide = otb_tray_grid(60, 1.0, 900.0, 320.0);
    assert_eq!((wide.columns, wide.zoom), (10, 1.0));
    let narrow = otb_tray_grid(12, 1.0, 180.0, 500.0);
    assert_eq!((narrow.columns, narrow.zoom), (3, 1.0));
}

#[test]
fn tray_hits_only_real_cells_on_small_screens() {
    for n in [1, 2, 5, 19, 96, 512] {
        let TrayGrid { columns, zoom } = otb_tray_grid(n, 1.3, 382.0, 241.0);
        let rows = (n + columns - 1) / columns;
        assert!((48 * columns + 26) as f32 * zoom <= 382.001);
        assert!((48 * rows + 26) as f32 * zoom <= 241.001);
        for i in 0..=n {
            let x = (36 + i % columns * 48) as f32 * zoom;
            let y = (36 + i / columns * 48) as f32 * zoom;
            assert_eq!(
                otb_tray_hit(n, columns, zoom, x, y),
                if i < n { i } else { -1 }
            );
        }
        assert_eq!(otb_tray_hit(n, columns, zoom, -1.0, 10.0), -1);
    }
}
