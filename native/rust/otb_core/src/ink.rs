//! Marks stay in image coordinates, independent of window zoom and opacity.
use crate::ink_shape::Shape;
use crate::pick::mix;

type Point = (i32, i32);
const RED: u32 = 0xff394d;

#[derive(Clone, Copy)]
struct Style {
    line: u32,
    highlight: u32,
    radius: f32,
    strength: f32,
}

impl Default for Style {
    fn default() -> Self {
        Self {
            line: RED,
            highlight: 0xffdf00,
            radius: 1.5,
            strength: 0.5,
        }
    }
}

enum Tool {
    Shape(Shape),
    Block,
}

enum Mark {
    Block(Point, Point),
    Pen(Vec<Point>),
    Shape(Shape, Point, Point),
    Highlight(Point, Point),
    Frame(Point, Point),
}

#[derive(Default)]
pub struct Ink {
    done: Vec<(Mark, Style)>,
    undone: Vec<(Mark, Style)>,
    current: Option<(Mark, Style)>,
    tool: Option<Tool>,
    style: Style,
}

impl Ink {
    pub fn arm(&mut self, key: usize) -> bool {
        match key {
            0x33..=0x38 => {
                let (line, highlight) = [
                    (RED, 0xffdf00),
                    (0x165aec, 0x64caff),
                    (0x008566, 0x4fe9ab),
                    (0x7731cd, 0xcda0ff),
                    (0xffffff, 0xffffff),
                    (0x141a26, 0x141a26),
                ][key - 0x33];
                self.style.line = line;
                self.style.highlight = highlight;
            }
            0x39 => self.style = Style::default(),
            0xdb => self.style.radius = (self.style.radius - 1.0).max(0.5),
            0xdd => self.style.radius = (self.style.radius + 1.0).min(4.5),
            0x54 => {
                self.style.strength = if self.style.strength >= 0.75 {
                    0.25
                } else {
                    self.style.strength + 0.25
                };
            }
            0x42 => self.tool = Some(Tool::Block),
            _ => {
                let Some(shape) = Shape::key(key) else {
                    return false;
                };
                self.tool = Some(Tool::Shape(shape));
            }
        }
        true
    }

    pub fn armed(&self) -> bool {
        self.tool.is_some()
    }

    pub fn cancel_tool(&mut self) -> bool {
        self.tool.take().is_some()
    }

    pub fn drawing(&self) -> bool {
        self.current.is_some()
    }

    pub fn begin(&mut self, keys: usize, p: Point) -> bool {
        let tool = self.tool.take();
        self.current = match keys & 12 {
            4 => Some(Mark::Pen(vec![p])),
            8 => Some(Mark::Highlight(p, p)),
            12 => Some(Mark::Frame(p, p)),
            _ => tool.map(|kind| match kind {
                Tool::Shape(shape) => Mark::Shape(shape, p, p),
                Tool::Block => Mark::Block(p, p),
            }),
        }
        .map(|mark| (mark, self.style));
        self.drawing()
    }

    pub fn extend(&mut self, p: Point) {
        match self.current.as_mut().map(|(mark, _)| mark) {
            Some(Mark::Pen(points)) => {
                if points.last() != Some(&p) {
                    points.push(p);
                }
            }
            Some(
                Mark::Block(_, end)
                | Mark::Highlight(_, end)
                | Mark::Frame(_, end)
                | Mark::Shape(_, _, end),
            ) => *end = p,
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
        let Some(mark) = self.done.pop() else {
            return false;
        };
        self.undone.push(mark);
        true
    }

    pub fn redo(&mut self) -> bool {
        if self.drawing() {
            return false;
        }
        let Some(mark) = self.undone.pop() else {
            return false;
        };
        self.done.push(mark);
        true
    }

    pub(crate) fn transform(
        &mut self,
        op: crate::pin_transform::Transform,
        width: i32,
        height: i32,
    ) {
        let map = |p: &mut Point| *p = op.point(*p, width, height);
        for (mark, _) in self
            .done
            .iter_mut()
            .chain(&mut self.undone)
            .chain(&mut self.current)
        {
            match mark {
                Mark::Pen(path) => path.iter_mut().for_each(map),
                Mark::Block(a, b)
                | Mark::Highlight(a, b)
                | Mark::Frame(a, b)
                | Mark::Shape(_, a, b) => {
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
        for (mark, style) in self.done.iter().chain(&self.current) {
            let radius = (style.radius * zoom).round().max(1.) as i32;
            let mut put = |x: i32, y: i32, highlight: bool| {
                if x < 0 || y < 0 || x >= width || y >= height {
                    return;
                }
                let pixel = &mut pixels[(y * width + x) as usize];
                // Leave the layered window's transparent corners intact.
                if *pixel >> 24 == 255 {
                    *pixel = 0xff000000
                        | if highlight {
                            mix(*pixel, style.highlight, style.strength)
                        } else {
                            style.line
                        };
                }
            };
            match mark {
                Mark::Pen(path) => {
                    let mut last = project(path[0]);
                    for &point in path {
                        let next = project(point);
                        stroke(last, next, radius, &mut put);
                        last = next;
                    }
                }
                Mark::Shape(kind, a, b) => {
                    kind.draw(project(*a), project(*b), zoom, |from, to| {
                        stroke(from, to, radius, &mut put)
                    });
                }
                Mark::Block(a, b) | Mark::Highlight(a, b) | Mark::Frame(a, b) => {
                    let ((x, y), (u, v)) = (project(*a), project(*b));
                    let (left, right, top, bottom) = (x.min(u), x.max(u), y.min(v), y.max(v));
                    let highlight = matches!(mark, Mark::Highlight(..));
                    let fill = highlight || matches!(mark, Mark::Block(..));
                    for row in top..=bottom {
                        if fill || row - top < radius * 2 || bottom - row < radius * 2 {
                            for col in left..=right {
                                put(col, row, highlight);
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

fn stroke(a: Point, b: Point, radius: i32, put: &mut impl FnMut(i32, i32, bool)) {
    let (dx, dy) = (b.0 - a.0, b.1 - a.1);
    let steps = dx.abs().max(dy.abs()).max(1);
    for i in 0..=steps {
        let x = a.0 + (i64::from(dx) * i64::from(i) / i64::from(steps)) as i32;
        let y = a.1 + (i64::from(dy) * i64::from(i) / i64::from(steps)) as i32;
        for row in -radius..=radius {
            for col in -radius..=radius {
                if row * row + col * col <= radius * radius {
                    put(x + col, y + row, false);
                }
            }
        }
    }
}

#[test]
fn styles_follow_the_mark_through_history() {
    let mut ink = Ink::default();
    ink.arm(0x42);
    ink.arm(0x35);
    assert!(ink.begin(0, (6, 5)));
    ink.extend((1, 1));
    ink.finish();
    assert!(!ink.armed());
    assert!(ink.undo());
    ink.arm(0x39);
    ink.transform(crate::pin_transform::Transform::Horizontal, 16, 8);
    assert!(ink.redo());
    ink.begin(4, (2, 2));
    ink.finish();
    let mut pixels = [0xffffffff; 128];
    ink.paint(&mut pixels, 16, 8, 1.);
    assert_eq!(pixels[3 * 16 + 11], 0xff008566);
    assert_eq!(pixels[2 * 16 + 2], 0xff000000 | RED);
    assert_eq!(pixels[4 * 16 + 6], 0xffffffff);
}

#[test]
fn thickness_and_opacity_have_limits() {
    let mut ink = Ink::default();
    for _ in 0..20 {
        ink.arm(0xdd);
    }
    assert_eq!(ink.style.radius, 4.5);
    for _ in 0..20 {
        ink.arm(0xdb);
    }
    assert_eq!(ink.style.radius, 0.5);
    ink.arm(0x34);
    ink.arm(0x54);
    ink.begin(8, (1, 1));
    ink.extend((3, 3));
    ink.finish();
    ink.arm(0x54);
    assert_eq!(ink.style.strength, 0.25);
    ink.arm(0x39);
    let mut pixels = [0xffffffff; 25];
    ink.paint(&mut pixels, 5, 5, 1.);
    assert_eq!(pixels[12], 0xff000000 | mix(0xffffff, 0x64caff, 0.75));
}

#[test]
fn one_drag_per_tool() {
    let mut ink = Ink::default();
    for key in b"SADO" {
        assert!(ink.arm(*key as usize));
        assert!(ink.begin(0, (2, 2)));
        ink.extend((20, 10));
        ink.finish();
        assert!(!ink.begin(0, (2, 2)));
        assert!(ink.undo());
        assert!(ink.redo());
    }
    ink.transform(crate::pin_transform::Transform::Right, 24, 16);
    let mut pixels = [0xffffffff; 384];
    ink.paint(&mut pixels, 16, 24, 1.);
    assert_eq!(pixels[20 * 16 + 5], 0xff000000 | RED);
    assert!(ink.arm(0x41));
    assert!(ink.cancel_tool());
    assert!(!ink.armed());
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
    assert!(matches!(ink.done.last(), Some((Mark::Highlight(..), _))));
    assert!(ink.redo());
    assert!(matches!(ink.done.last(), Some((Mark::Frame(..), _))));
    ink.begin(4, (5, 5));
    assert!(!ink.redo());
    ink.finish();
    assert!(!ink.redo());
}
