//! QR codes (ISO/IEC 18004: byte mode, UTF-8, error correction M, versions 1 to 10).

use crate::clip;
use crate::ffi::string;

const VERSIONS: usize = 10;
const RAW: [usize; VERSIONS + 1] = [0, 26, 44, 70, 100, 134, 172, 196, 242, 292, 346]; // codewords in all
const CHECK: [usize; VERSIONS + 1] = [0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26]; // for each block, level M
const BLOCKS: [usize; VERSIONS + 1] = [0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5];
const ALIGN: [&[i32]; VERSIONS + 1] = [&[], &[], &[6, 18], &[6, 22], &[6, 26], &[6, 30], &[6, 34], &[6, 22, 38], &[6, 24, 42], &[6, 26, 46], &[6, 28, 50]];

/// The product in the code's field of 256 numbers.
fn times(a: u8, b: u8) -> u8 {
    let mut z = 0u8;
    for i in (0..8).rev() {
        z = (z << 1) ^ ((z >> 7) * 0x1D);
        z ^= (b >> i & 1) * a;
    }
    z
}

fn divisor(degree: usize) -> Vec<u8> {
    let mut result = vec![0u8; degree];
    result[degree - 1] = 1;
    let mut root = 1u8;
    for _ in 0..degree {
        for j in 0..degree {
            result[j] = times(result[j], root) ^ result.get(j + 1).copied().unwrap_or(0);
        }
        root = times(root, 2);
    }
    result
}

fn remainder(data: &[u8], divisor: &[u8]) -> Vec<u8> {
    let mut result = vec![0u8; divisor.len()];
    for byte in data {
        let factor = byte ^ result[0];
        result.rotate_left(1);
        *result.last_mut().unwrap_or(&mut 0) = 0;
        for (cell, by) in result.iter_mut().zip(divisor) {
            *cell ^= times(*by, factor);
        }
    }
    result
}

#[derive(Clone)]
pub struct Code {
    pub size: i32,
    pub dark: Vec<bool>, // row by row
    fixed: Vec<bool>,
}

impl Code {
    fn new(version: usize) -> Code {
        let size = version as i32 * 4 + 17;
        let cells = (size * size) as usize;
        Code { size, dark: vec![false; cells], fixed: vec![false; cells] }
    }

    fn index(&self, x: i32, y: i32) -> usize {
        (y * self.size + x) as usize
    }

    pub fn at(&self, x: i32, y: i32) -> bool {
        self.dark[self.index(x, y)]
    }

    fn fix(&mut self, x: i32, y: i32, on: bool) {
        let index = self.index(x, y);
        self.dark[index] = on;
        self.fixed[index] = true;
    }

    fn finder(&mut self, cx: i32, cy: i32) {
        for dy in -4i32..=4 {
            for dx in -4i32..=4 {
                let (ring, x, y) = (dx.abs().max(dy.abs()), cx + dx, cy + dy);
                if (0..self.size).contains(&x) && (0..self.size).contains(&y) {
                    self.fix(x, y, ring != 2 && ring != 4);
                }
            }
        }
    }

    fn format(&mut self, mask: i32) {
        let mut rest = mask; // level M is 00
        for _ in 0..10 {
            rest = rest << 1 ^ (rest >> 9) * 0x537;
        }
        let bits = (mask << 10 | rest) ^ 0x5412;
        let bit = |i: i32| bits >> i & 1 != 0;
        for i in 0..=5 {
            self.fix(8, i, bit(i));
        }
        self.fix(8, 7, bit(6));
        self.fix(8, 8, bit(7));
        self.fix(7, 8, bit(8));
        for i in 9..15 {
            self.fix(14 - i, 8, bit(i));
        }
        for i in 0..8 {
            self.fix(self.size - 1 - i, 8, bit(i));
        }
        for i in 8..15 {
            self.fix(8, self.size - 15 + i, bit(i));
        }
        self.fix(8, self.size - 8, true);
    }

    fn patterns(&mut self, version: usize) {
        for i in 0..self.size {
            self.fix(6, i, i % 2 == 0);
            self.fix(i, 6, i % 2 == 0);
        }
        self.finder(3, 3);
        self.finder(self.size - 4, 3);
        self.finder(3, self.size - 4);
        let places = ALIGN[version];
        for (i, x) in places.iter().enumerate() {
            for (j, y) in places.iter().enumerate() {
                let last = places.len() - 1;
                if (i == 0 && (j == 0 || j == last)) || (i == last && j == 0) {
                    continue; // a finder is there
                }
                for dy in -2i32..=2 {
                    for dx in -2i32..=2 {
                        self.fix(x + dx, y + dy, dx.abs().max(dy.abs()) != 1);
                    }
                }
            }
        }
        self.format(0);
        if version < 7 {
            return;
        }
        let mut rest = version as i32;
        for _ in 0..12 {
            rest = rest << 1 ^ (rest >> 11) * 0x1F25;
        }
        let bits = (version as i32) << 12 | rest;
        for i in 0..18 {
            let (a, b) = (self.size - 11 + i % 3, i / 3);
            self.fix(a, b, bits >> i & 1 != 0);
            self.fix(b, a, bits >> i & 1 != 0);
        }
    }

    fn fill(&mut self, words: &[u8]) {
        let mut bits = words.iter().flat_map(|word| (0..8).rev().map(move |i| word >> i & 1 != 0));
        let mut right = self.size - 1;
        while right >= 1 {
            if right == 6 {
                right = 5;
            }
            for step in 0..self.size {
                for x in [right, right - 1] {
                    let y = if (right + 1) & 2 == 0 { self.size - 1 - step } else { step };
                    let index = self.index(x, y);
                    if !self.fixed[index] {
                        if let Some(bit) = bits.next() {
                            self.dark[index] = bit;
                        }
                    }
                }
            }
            right -= 2;
        }
    }

    fn mask(&mut self, mask: i32) {
        for y in 0..self.size {
            for x in 0..self.size {
                let flip = match mask {
                    0 => (x + y) % 2,
                    1 => y % 2,
                    2 => x % 3,
                    3 => (x + y) % 3,
                    4 => (x / 3 + y / 2) % 2,
                    5 => x * y % 2 + x * y % 3,
                    6 => (x * y % 2 + x * y % 3) % 2,
                    _ => ((x + y) % 2 + x * y % 3) % 2,
                } == 0;
                let index = self.index(x, y);
                self.dark[index] ^= flip && !self.fixed[index];
            }
        }
    }

    /// How hard it is to read: runs, blocks, shapes like the finder, and too much of one colour.
    fn penalty(&self) -> i32 {
        const SHAPE: [bool; 11] = [true, false, true, true, true, false, true, false, false, false, false];
        let size = self.size;
        let mut score = 0;
        for turned in [false, true] {
            for a in 0..size {
                let line: Vec<bool> = (0..size).map(|b| if turned { self.at(a, b) } else { self.at(b, a) }).collect();
                let mut run = 0;
                for (b, cell) in line.iter().enumerate() {
                    run = if b > 0 && line[b - 1] == *cell { run + 1 } else { 1 };
                    score += match run {
                        5 => 3,
                        6.. => 1,
                        _ => 0,
                    };
                }
                for part in line.windows(11) {
                    score += 40 * (part == SHAPE) as i32 + 40 * part.iter().rev().eq(SHAPE.iter()) as i32;
                }
            }
        }
        for y in 0..size - 1 {
            for x in 0..size - 1 {
                let cell = self.at(x, y);
                score += 3 * (cell == self.at(x + 1, y) && cell == self.at(x, y + 1) && cell == self.at(x + 1, y + 1)) as i32;
            }
        }
        let on = self.dark.iter().filter(|cell| **cell).count() as i32;
        score + (on * 20 - size * size * 10).abs() / (size * size) * 10
    }
}

fn data_words(version: usize) -> usize {
    RAW[version] - CHECK[version] * BLOCKS[version]
}

/// None when the text is empty or too long.
pub fn make(text: &str) -> Option<Code> {
    let bytes = text.as_bytes();
    if bytes.is_empty() {
        return None;
    }
    let head = |version: usize| 4 + if version < 10 { 8 } else { 16 };
    let version = (1..=VERSIONS).find(|v| head(*v) + bytes.len() * 8 <= data_words(*v) * 8)?;
    let mut bits: Vec<bool> = Vec::new();
    let mut add = |value: usize, count: usize| bits.extend((0..count).rev().map(|i| value >> i & 1 != 0));
    add(4, 4);
    add(bytes.len(), head(version) - 4);
    for byte in bytes {
        add(usize::from(*byte), 8);
    }
    let room = data_words(version);
    bits.resize((bits.len() + 4).min(room * 8).next_multiple_of(8), false);
    let mut data: Vec<u8> = bits.chunks(8).map(|part| part.iter().fold(0, |byte, bit| byte << 1 | *bit as u8)).collect();
    let pad = [0xEC, 0x11].into_iter().cycle().take(room - data.len());
    data.extend(pad);
    // Split into blocks, each with its own check words, then dealt out in turn.
    let (blocks, check) = (BLOCKS[version], CHECK[version]);
    let (small, each) = (blocks - RAW[version] % blocks, RAW[version] / blocks - check);
    let by = divisor(check);
    let mut rest = data.as_slice();
    let parts: Vec<(&[u8], Vec<u8>)> = (0..blocks)
        .map(|i| {
            let (part, after) = rest.split_at(each + (i >= small) as usize);
            rest = after;
            (part, remainder(part, &by))
        })
        .collect();
    let dealt = (0..=each).flat_map(|i| parts.iter().filter_map(move |part| part.0.get(i)));
    let words: Vec<u8> = dealt.chain((0..check).flat_map(|i| parts.iter().map(move |part| &part.1[i]))).copied().collect();
    let mut code = Code::new(version);
    code.patterns(version);
    code.fill(&words);
    (0..8)
        .map(|mask| {
            let mut tried = code.clone();
            tried.mask(mask);
            tried.format(mask);
            tried
        })
        .min_by_key(Code::penalty)
}

/// Writes one byte (0 or 1) for each cell and answers the side; 0 when there is no code or no room.
///
/// # Safety
/// `text` holds `len` units and `out` `room` bytes.
#[no_mangle]
pub unsafe extern "C" fn otb_qr_make(text: *const u16, len: usize, out: *mut u8, room: usize) -> i32 {
    match make(&string(text, len)) {
        Some(code) if code.dark.len() <= room && !out.is_null() => {
            for (i, cell) in code.dark.iter().enumerate() {
                *out.add(i) = *cell as u8;
            }
            code.size
        }
        _ => 0,
    }
}

/// Puts the code on the clipboard as a picture with its white margin.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_qr_copy(text: *const u16, len: usize) -> bool {
    const MODULE: i32 = 10;
    const QUIET: i32 = 4;
    let Some(code) = make(&string(text, len)) else { return false };
    let side = (code.size + 2 * QUIET) * MODULE;
    let inside = 0..code.size;
    clip::put_picture(side, |x, y| {
        let (column, row) = (x / MODULE - QUIET, y / MODULE - QUIET);
        inside.contains(&column) && inside.contains(&row) && code.at(column, row)
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Reads a code back: the mask from its format bits, the words in the order they were laid, the text without its
    /// check words. Also proves each block's check words.
    fn read(code: &Code) -> String {
        let version = (code.size as usize - 17) / 4;
        let format = (0..=5).map(|i| (i, 8, i)).chain([(6, 8, 7), (7, 8, 8), (8, 7, 8)]).chain((9..15).map(|i| (i, 14 - i, 8)));
        let bits = format.fold(0, |bits, (i, x, y)| bits | (code.at(x, y) as i32) << i) ^ 0x5412;
        assert_eq!(bits >> 13, 0, "level M");
        let mut plain = code.clone();
        plain.mask(bits >> 10 & 7);
        let mut laid = Vec::new();
        let mut right = code.size - 1;
        while right >= 1 {
            if right == 6 {
                right = 5;
            }
            for step in 0..code.size {
                for x in [right, right - 1] {
                    let y = if (right + 1) & 2 == 0 { code.size - 1 - step } else { step };
                    if !code.fixed[code.index(x, y)] {
                        laid.push(plain.at(x, y));
                    }
                }
            }
            right -= 2;
        }
        let words: Vec<u8> = laid.chunks_exact(8).map(|part| part.iter().fold(0, |byte, bit| byte << 1 | *bit as u8)).collect();
        assert_eq!(words.len(), RAW[version]);
        let (blocks, check) = (BLOCKS[version], CHECK[version]);
        let (small, each) = (blocks - RAW[version] % blocks, RAW[version] / blocks - check);
        let mut parts = vec![Vec::new(); blocks];
        let mut next = words.iter().copied();
        for i in 0..=each {
            for (block, part) in parts.iter_mut().enumerate() {
                if i < each || block >= small {
                    part.push(next.next().unwrap());
                }
            }
        }
        for part in 0..blocks {
            let sums: Vec<u8> = (0..check).map(|i| words[data_words(version) + i * blocks + part]).collect();
            assert_eq!(remainder(&parts[part], &divisor(check)), sums);
        }
        let data = parts.concat();
        let bit = |i: usize| usize::from(data[i / 8] >> (7 - i % 8) & 1);
        let number = |from: usize, count: usize| (from..from + count).fold(0, |n, i| n << 1 | bit(i));
        assert_eq!(number(0, 4), 4);
        let head = if version < 10 { 8 } else { 16 };
        let bytes = (0..number(4, head)).map(|i| number(4 + head + i * 8, 8) as u8).collect();
        String::from_utf8(bytes).unwrap()
    }

    #[test]
    fn every_version_reads_back() {
        for (length, version) in [(1, 1), (14, 1), (20, 2), (40, 3), (60, 4), (80, 5), (100, 6), (120, 7), (150, 8), (178, 9), (210, 10)] {
            let text = "가".to_string() + &"x".repeat(length);
            let text = &text[if length < 4 { 3 } else { 0 }..];
            let code = make(text).unwrap();
            assert!(code.size >= version * 4 + 13, "{length}");
            assert_eq!(read(&code), text);
        }
        assert!(make("").is_none() && make(&"a".repeat(300)).is_none());
    }

    #[test]
    fn corners() {
        let code = make("HELLO").unwrap();
        assert!(code.size == 21 && code.at(0, 0) && !code.at(1, 1) && code.at(3, 3) && !code.at(7, 7) && code.at(8, 13));
        assert_eq!(make(&"a".repeat(200)).unwrap().size, 57);
    }
}
