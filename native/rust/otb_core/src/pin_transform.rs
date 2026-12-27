//! Pixel and annotation coordinates share one transform. A quarter turn
//! walks permutation cycles using one temporary bit per pixel.
#[derive(Clone, Copy)]
pub(crate) enum Transform {
    Right,
    Left,
    Horizontal,
    Vertical,
    Half,
}

impl Transform {
    pub fn point(self, (x, y): (i32, i32), w: i32, h: i32) -> (i32, i32) {
        match self {
            Self::Right => (h - 1 - y, x),
            Self::Left => (y, w - 1 - x),
            Self::Horizontal => (w - 1 - x, y),
            Self::Vertical => (x, h - 1 - y),
            Self::Half => (w - 1 - x, h - 1 - y),
        }
    }

    pub fn pixels(self, data: &mut [u32], w: i32, h: i32) -> (i32, i32) {
        let width = w as usize;
        match self {
            Self::Half => data.reverse(),
            Self::Horizontal | Self::Vertical => {
                if matches!(self, Self::Vertical) {
                    data.reverse();
                }
                for row in data.chunks_exact_mut(width) {
                    row.reverse();
                }
            }
            Self::Right | Self::Left => {
                let mut seen = vec![0u8; data.len().div_ceil(8)];
                for start in 0..data.len() {
                    if seen[start / 8] & (1 << (start % 8)) != 0 {
                        continue;
                    }
                    let mut at = start;
                    let mut carry = data[start];
                    loop {
                        seen[at / 8] |= 1 << (at % 8);
                        let (x, y) = self.point(((at % width) as i32, (at / width) as i32), w, h);
                        at = y as usize * h as usize + x as usize;
                        std::mem::swap(&mut carry, &mut data[at]);
                        if at == start {
                            break;
                        }
                    }
                }
                return (h, w);
            }
        }
        (w, h)
    }
}

#[test]
fn rectangular_turns_and_reflections() {
    use Transform::*;
    for (op, inverse, expected) in [
        (Right, Left, [4, 1, 5, 2, 6, 3]),
        (Left, Right, [3, 6, 2, 5, 1, 4]),
        (Horizontal, Horizontal, [3, 2, 1, 6, 5, 4]),
        (Vertical, Vertical, [4, 5, 6, 1, 2, 3]),
        (Half, Half, [6, 5, 4, 3, 2, 1]),
    ] {
        let mut pixels = [1, 2, 3, 4, 5, 6];
        let (w, h) = op.pixels(&mut pixels, 3, 2);
        assert_eq!(pixels, expected);
        assert_eq!(inverse.pixels(&mut pixels, w, h), (3, 2));
        assert_eq!(pixels, [1, 2, 3, 4, 5, 6]);
    }
}

#[test]
fn rotation_preserves_redo_alignment() {
    let mut ink = crate::ink::Ink::default();
    ink.begin(8, (1, 1));
    ink.extend((3, 2));
    ink.finish();
    assert!(ink.undo());
    ink.transform(Transform::Right, 10, 8);
    assert!(ink.redo());
    let mut data = vec![0xffffffff; 80];
    ink.paint(&mut data, 8, 10, 1.);
    assert_ne!(data[2 * 8 + 6], 0xffffffff);
    assert_eq!(data[2 * 8 + 1], 0xffffffff);
}
