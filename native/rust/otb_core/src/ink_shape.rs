//! Shape endpoints are stored in source image pixels. Generate strokes only at paint time.
use std::f32::consts::TAU;

type Point = (i32, i32);

#[derive(Clone, Copy)]
pub(crate) enum Shape {
    Line,
    Arrow,
    Both,
    Oval,
}

impl Shape {
    pub fn key(key: usize) -> Option<Self> {
        match key {
            0x53 => Some(Self::Line),
            0x41 => Some(Self::Arrow),
            0x44 => Some(Self::Both),
            0x4f => Some(Self::Oval),
            _ => None,
        }
    }

    pub fn draw(self, a: Point, b: Point, zoom: f32, mut segment: impl FnMut(Point, Point)) {
        let (dx, dy) = ((b.0 - a.0) as f32, (b.1 - a.1) as f32);
        if matches!(self, Self::Oval) && dx != 0. && dy != 0. {
            let steps = (dx.abs().max(dy.abs()).sqrt() * 5.).ceil().max(16.) as i32;
            let point = |i: i32| {
                let (sin, cos) = (TAU * i as f32 / steps as f32).sin_cos();
                (
                    a.0 + (dx * 0.5 * (1. + cos)).round() as i32,
                    a.1 + (dy * 0.5 * (1. + sin)).round() as i32,
                )
            };
            let mut last = point(0);
            for i in 1..=steps {
                let next = point(i % steps);
                segment(last, next);
                last = next;
            }
            return;
        }
        segment(a, b);
        let length = dx.hypot(dy);
        if matches!(self, Self::Line | Self::Oval) || length < 2. {
            return;
        }
        let scale = (16. * zoom).min(length * 0.35) / length;
        let mut head = |tip: Point, sign: f32| {
            for side in [-0.5, 0.5] {
                let x = tip.0 + ((dx - side * dy) * sign * scale).round() as i32;
                let y = tip.1 + ((dy + side * dx) * sign * scale).round() as i32;
                segment(tip, (x, y));
            }
        };
        head(b, -1.);
        if matches!(self, Self::Both) {
            head(a, 1.);
        }
    }
}

#[test]
fn directed_strokes_and_closed_oval() {
    for (shape, count) in [(Shape::Line, 1), (Shape::Arrow, 3), (Shape::Both, 5)] {
        let mut parts = Vec::new();
        shape.draw((100, 20), (10, 20), 1., |a, b| parts.push((a, b)));
        assert_eq!(parts.len(), count);
        for &(a, b) in parts.iter().skip(1) {
            assert!(b.0 > 10 && b.0 < 100 && a.1 != b.1);
        }
    }
    let mut parts = Vec::new();
    Shape::Oval.draw((100, 60), (10, 20), 1., |a, b| parts.push((a, b)));
    assert_eq!(parts.first().unwrap().0, parts.last().unwrap().1);
    assert!(parts
        .iter()
        .all(|&((x, y), _)| (10..=100).contains(&x) && (20..=60).contains(&y)));
}
