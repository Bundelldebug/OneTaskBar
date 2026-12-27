//! Marks stay in image coordinates, independent of window zoom and opacity.
use crate::pick::mix;

type Point = (i32, i32);
const RED: u32 = 0xff394d;

enum Mark {
    Pen(Vec<Point>),
    Highlight(Point, Point),
    Frame(Point, Point),
}

#[derive(Default)]
pub struct Ink {
    done: Vec<Mark>,
    undone: Vec<Mark>,
    current: Option<Mark>,
}

impl Ink {
    pub fn drawing(&self) -> bool {
        self.current.is_some()
    }

    pub fn begin(&mut self, keys: usize, p: Point) -> bool {
        self.current = match keys & 12 {
            4 => Some(Mark::Pen(vec![p])),
            8 => Some(Mark::Highlight(p, p)),
            12 => Some(Mark::Frame(p, p)),
            _ => None,
        };
        self.drawing()
    }

    pub fn extend(&mut self, p: Point) {
        match &mut self.current {
            Some(Mark::Pen(points)) => {
                if points.last() != Some(&p) {
                    points.push(p);
                }
            }
            Some(Mark::Highlight(_, end) | Mark::Frame(_, end)) => *end = p,
            None => {}
        }
    }

    pub fn finish(&mut self) {
        if let Some(mark) = self.current.take() {
            self.undone.clear();
            self.done.push(mark);
        }
    }

    pub fn undo(&mut self) -> bool {
        if self.current.take().is_some() {
            return true;
        }
        let Some(mark) = self.done.pop() else { return false };
        self.undone.push(mark);
        true
    }

    pub fn redo(&mut self) -> bool {
        if self.drawing() {
            return false;
        }
        let Some(mark) = self.undone.pop() else { return false };
        self.done.push(mark);
        true
    }

    pub(crate) fn transform(&mut self, op: crate::pin_transform::Transform, width: i32, height: i32) {
        let map = |p: &mut Point| *p = op.point(*p, width, height);
        for mark in self.done.iter_mut().chain(&mut self.undone).chain(&mut self.current) {
            match mark {
                Mark::Pen(path) => path.iter_mut().for_each(map),
                Mark::Highlight(a, b) | Mark::Frame(a, b) => {
                    map(a);
                    map(b);
                }
            }
        }
    }

    pub fn paint(&self, pixels: &mut [u32], width: i32, height: i32, zoom: f32) {
        let project = |(x, y): Point| {
            (
                (x as f32 * zoom).round() as i32,
                (y as f32 * zoom).round() as i32,
            )
        };
        let radius = (1.5 * zoom).round().max(1.) as i32;
        let mut put = |x: i32, y: i32, highlight: bool| {
            if x < 0 || y < 0 || x >= width || y >= height {
                return;
            }
            let pixel = &mut pixels[(y * width + x) as usize];
            // Leave the layered window's transparent corners intact.
            if *pixel >> 24 == 255 {
                *pixel = 0xff000000
                    | if highlight {
                        mix(*pixel, 0xffdf00, 0.5)
                    } else {
                        RED
                    };
            }
        };
        for mark in self.done.iter().chain(&self.current) {
            match mark {
                Mark::Pen(path) => {
                    let mut last = project(path[0]);
                    for &point in path {
                        let next = project(point);
                        let (dx, dy) = (next.0 - last.0, next.1 - last.1);
                        let steps = dx.abs().max(dy.abs()).max(1);
                        for i in 1..=steps {
                            let x = last.0 + dx * i / steps;
                            let y = last.1 + dy * i / steps;
                            for row in -radius..=radius {
                                for col in -radius..=radius {
                                    if row * row + col * col <= radius * radius {
                                        put(x + col, y + row, false);
                                    }
                                }
                            }
                        }
                        last = next;
                    }
                }
                Mark::Highlight(a, b) | Mark::Frame(a, b) => {
                    let ((x, y), (u, v)) = (project(*a), project(*b));
                    let (left, right, top, bottom) = (x.min(u), x.max(u), y.min(v), y.max(v));
                    let fill = matches!(mark, Mark::Highlight(..));
                    for row in top..=bottom {
                        if fill || row - top < radius * 2 || bottom - row < radius * 2 {
                            for col in left..=right {
                                put(col, row, fill);
                            }
                        } else {
                            for offset in 0..(radius * 2).min(right - left + 1) {
                                put(left + offset, row, false);
                                put(right - offset, row, false);
                            }
                        }
                    }
                }
            }
        }
    }
}

#[test]
fn layered_marks_at_two_sizes() {
    let mut ink = Ink::default();
    assert!(!ink.begin(0, (0, 0)));
    ink.begin(8, (14, 14));
    ink.extend((2, 2));
    ink.finish();
    ink.begin(12, (2, 2));
    ink.extend((14, 14));
    ink.finish();
    ink.begin(4, (0, 0));
    ink.extend((15, 15));
    ink.finish();
    for zoom in [1, 2] {
        let w = 16 * zoom;
        let mut image = vec![0xffffffff; w * w];
        image[0] = 0;
        ink.paint(&mut image, w as i32, w as i32, zoom as f32);
        assert_eq!(image[0], 0);
        assert_eq!(image[8 * zoom * (w + 1)], 0xff000000 | RED);
        assert_eq!(image[(8 * w + 2) * zoom], 0xff000000 | RED);
    }
    assert!(ink.undo());
    assert!(ink.undo());
    let mut image = [0xffffffff; 256];
    ink.paint(&mut image, 16, 16, 1.);
    assert_eq!(image[136], 0xff000000 | mix(0xffffff, 0xffdf00, 0.5));
    assert_eq!(image[0], 0xffffffff);
    assert!(ink.undo());
    assert!(!ink.undo());
    assert!(ink.redo());
    assert!(matches!(ink.done.last(), Some(Mark::Highlight(..))));
    assert!(ink.redo());
    assert!(matches!(ink.done.last(), Some(Mark::Frame(..))));
    ink.begin(4, (5, 5));
    assert!(!ink.redo());
    ink.finish();
    assert!(!ink.redo());
}
