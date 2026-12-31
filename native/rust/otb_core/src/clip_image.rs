//! In-memory image entries. The panel holds one shared owner per entry.
//! No clipboard handles or pointers into clipboard memory escape the reader.
use crate::{clip, pick::scale_at, pin};
use windows::Win32::Foundation::{HWND, POINT};

#[cfg(test)]
use crate::ink::Ink;

// Choose a deterministic representation from opaque pixels so identical
// artwork copied in different bitmap formats still shares a history entry.
#[derive(PartialEq)]
enum Stored {
    Indexed(Box<[u32]>, Box<[u8]>),
    Runs(Box<[u32]>),
    Rgb(Box<[[u8; 3]]>),
}

impl Stored {
    fn indexed(source: &[u32], limit: usize) -> Option<Self> {
        let space = limit.checked_sub(source.len())?;
        let mut lookup = std::collections::HashMap::new();
        let mut palette = Vec::new();
        let mut indices = Vec::with_capacity(source.len().min(1024));
        for &colour in source {
            let index = match lookup.get(&colour) {
                Some(&index) => index,
                None => {
                    if palette.len() == 256 || (palette.len() + 1) * 4 > space {
                        return None;
                    }
                    let index = palette.len() as u8;
                    palette.push(colour);
                    lookup.insert(colour, index);
                    index
                }
            };
            indices.push(index);
        }
        Some(Self::Indexed(palette.into_boxed_slice(), indices.into_boxed_slice()))
    }

    fn pack(source: &[u32]) -> Option<Self> {
        const BUDGET: usize = 16 * 1024 * 1024;
        let limit = (source.len() * 3).min(BUDGET);
        // Count before allocating. A noisy 4K capture can exceed the budget
        // without ever building a temporary 16 MiB run buffer.
        let encoded = || {
            let mut rest = source;
            std::iter::from_fn(move || {
                let pixel = *rest.first()?;
                let mut count = 1;
                while count < rest.len() && count < 256 && rest[count] == pixel {
                    count += 1;
                }
                rest = &rest[count..];
                Some(pixel | (((count - 1) as u32) << 24))
            })
        };
        let count = encoded().take(limit / 4 + 1).count();
        let best = (count * 4).min(limit);
        if best > source.len() + 4 {
            if let Some(indexed) = Self::indexed(source, best - 1) {
                return Some(indexed);
            }
        }
        if count * 4 <= limit {
            let mut runs = Vec::with_capacity(count);
            runs.extend(encoded());
            return Some(Self::Runs(runs.into_boxed_slice()));
        }
        if source.len() * 3 > BUDGET {
            return None;
        }
        let rgb = source
            .iter()
            .map(|p| {
                let [b, g, r, _] = p.to_le_bytes();
                [b, g, r]
            })
            .collect();
        Some(Self::Rgb(rgb))
    }

    fn append(&self, out: &mut Vec<u32>, alpha: u32) {
        match self {
            Self::Indexed(palette, indices) => {
                out.extend(indices.iter().map(|&i| palette[i as usize] | alpha));
            }
            Self::Runs(runs) => {
                for &value in runs.iter() {
                    out.resize(
                        out.len() + 1 + (value >> 24) as usize,
                        value & 0xffffff | alpha,
                    );
                }
            }
            Self::Rgb(rgb) => out.extend(
                rgb.iter()
                    .map(|&[b, g, r]| u32::from_le_bytes([b, g, r, 0]) | alpha),
            ),
        }
    }
}

impl Image {
    fn original(&self) -> Vec<u32> {
        let mut pixels = Vec::with_capacity((self.width * self.height) as usize);
        self.pixels.append(&mut pixels, 0);
        pixels
    }

    fn bitmap(&self) -> Vec<u32> {
        let mut dib = clip::bitmap_header(self.width, self.height);
        self.pixels.append(&mut dib, 0xff000000);
        dib
    }
}

#[no_mangle]
pub unsafe extern "C" fn otb_clip_bytes(image: *const Image) -> usize {
    let Some(image) = image.as_ref() else { return 0 };
    match &image.pixels {
        Stored::Indexed(palette, indices) => palette.len() * 4 + indices.len(),
        Stored::Runs(runs) => runs.len() * 4,
        Stored::Rgb(rgb) => rgb.len() * 3,
    }
}

fn rgb16(dib: &[u8], header: usize, w: i32, height: i32, compression: i32) -> Option<Vec<u32>> {
    let mut offset = header;
    let green = match compression {
        0 => 5,
        3 => {
            if header == 40 {
                offset += 12;
            }
            match dib.get(40..52)? {
                [0, 124, 0, 0, 224, 3, 0, 0, 31, 0, 0, 0] => 5,
                [0, 248, 0, 0, 224, 7, 0, 0, 31, 0, 0, 0] => 6,
                _ => return None,
            }
        }
        _ => return None,
    };
    let stride = (w as usize * 2).next_multiple_of(4);
    let h = height.unsigned_abs() as usize;
    let data = dib.get(offset..offset + stride * h)?;
    let mut pixels = Vec::with_capacity(w as usize * h);
    let expand = |v: u32, bits: u32| {
        let max = (1 << bits) - 1;
        ((v & max) * 255 + max / 2) / max
    };
    for y in 0..h {
        let row = if height > 0 { h - y - 1 } else { y };
        let start = row * stride;
        for pair in data[start..start + w as usize * 2].chunks_exact(2) {
            let p = u32::from(u16::from_le_bytes([pair[0], pair[1]]));
            pixels.push(
                expand(p, 5) | (expand(p >> 5, green) << 8) | (expand(p >> (5 + green), 5) << 16),
            );
        }
    }
    Some(pixels)
}

pub struct Image {
    pixels: Stored,
    width: i32,
    height: i32,
    thumb: Vec<u32>,
}

#[repr(C)]
pub struct Preview {
    width: i32,
    height: i32,
    thumb_width: i32,
    thumb_height: i32,
    pixels: *const u32,
}

// BI_RGB tables are RGBQUADs. Rows start on DWORD boundaries and
// each byte contains its leftmost index in the most significant bits.
fn palette_pixels(dib: &[u8], header: usize, w: usize, height: i32, bits: usize, used: usize) -> Option<Vec<u32>> {
    let maximum = 1usize << bits;
    let count = if used == 0 { maximum } else { used };
    if count > maximum {
        return None;
    }
    let start = header + count * 4;
    let table: Vec<u32> = dib.get(header..start)?.chunks_exact(4)
        .map(|c| u32::from_le_bytes([c[0], c[1], c[2], 0]))
        .collect();
    let stride = (w * bits).div_ceil(32) * 4;
    let rows = height.unsigned_abs() as usize;
    let data = dib.get(start..start + rows * stride)?;
    let mut pixels = Vec::with_capacity(w * rows);
    for y in 0..rows {
        let row = if height < 0 { y } else { rows - 1 - y };
        let bytes = &data[row * stride..][..stride];
        for x in 0..w {
            let bit = x * bits;
            let index = (bytes[bit / 8] as usize >> (8 - bits - bit % 8)) & (maximum - 1);
            pixels.push(*table.get(index)?);
        }
    }
    Some(pixels)
}

fn decode(dib: &[u8]) -> Option<(Box<Image>, Preview)> {
    let head = dib.get(..40)?;
    let word = |i: usize| i32::from_le_bytes(head[i..i + 4].try_into().unwrap());
    let (w, h) = (word(4), word(8).checked_abs()?);
    if !matches!(word(0), 40 | 52 | 56 | 108 | 124)
        || word(12) & 65535 != 1
        || w <= 0
        || h <= 0
        || i64::from(w) * i64::from(h) > 8 * 1024 * 1024
        || (word(32) != 0 && !matches!(word(12) >> 16, 1 | 4 | 8))
    {
        return None;
    }
    if w > 16384 || h > 16384 {
        return None;
    }
    let bits = word(12) >> 16;
    let (pixels, width, height) = if matches!(bits, 1 | 4 | 8) {
        if word(16) != 0 {
            return None;
        }
        let pixels = palette_pixels(dib, word(0) as usize, w as usize, word(8), bits as usize, word(32) as usize)?;
        (pixels, w, h)
    } else if bits == 16 {
        (rgb16(dib, word(0) as usize, w, word(8), word(16))?, w, h)
    } else {
        if word(16) == 3 && dib.get(40..52)? != [0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0] {
            return None;
        }
        clip::pixels_of(dib)?
    };
    let stored = Stored::pack(&pixels)?;
    let ratio = (320. / width as f32).min(144. / height as f32).min(1.);
    let thumb = if ratio == 1. {
        pixels
    } else {
        pin::shrunk(&pixels, width, height, ratio)
    };
    let view = Preview {
        width,
        height,
        thumb_width: (width as f32 * ratio).round().max(1.) as i32,
        thumb_height: (height as f32 * ratio).round().max(1.) as i32,
        pixels: thumb.as_ptr(),
    };
    Some((
        Box::new(Image {
            pixels: stored,
            width,
            height,
            thumb,
        }),
        view,
    ))
}

// The caller supplies a locked DIB and a writable preview. Preview pixels
// are borrowed until the last panel or history owner releases the image.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_image(
    data: *const u8,
    len: usize,
    out: *mut Preview,
) -> *mut Image {
    if data.is_null() || out.is_null() || len > 33 * 1024 * 1024 {
        return std::ptr::null_mut();
    }
    let Some((image, view)) = decode(std::slice::from_raw_parts(data, len)) else {
        return std::ptr::null_mut();
    };
    *out = view;
    Box::into_raw(image)
}

#[no_mangle]
pub unsafe extern "C" fn otb_clip_release(image: *mut Image) {
    if !image.is_null() {
        drop(Box::from_raw(image));
    }
}

#[no_mangle]
pub unsafe extern "C" fn otb_clip_same(a: *const Image, b: *const Image) -> bool {
    let (Some(a), Some(b)) = (a.as_ref(), b.as_ref()) else { return false };
    a.width == b.width && a.height == b.height && a.thumb == b.thumb && a.pixels == b.pixels
}

#[no_mangle]
pub unsafe extern "C" fn otb_clip_restore(image: *const Image, owner: HWND) -> bool {
    let Some(image) = image.as_ref() else { return false };
    let dib = image.bitmap();
    clip::copy_bitmap(owner, &dib)
}

#[no_mangle]
pub unsafe extern "C" fn otb_drag_image(image: *const Image) -> bool {
    let Some(image) = image.as_ref() else { return false };
    let dib = image.bitmap();
    crate::outbound::image(&dib, false)
}

#[no_mangle]
pub unsafe extern "C" fn otb_clip_display(image: *const Image, x: i32, y: i32) -> bool {
    let Some(image) = image.as_ref() else { return false };
    let (scale, work) = scale_at(POINT { x, y });
    let (width, height) = (image.width, image.height);
    let size = (0.8 * (work.right - work.left) as f32 / width as f32)
        .min(0.8 * (work.bottom - work.top) as f32 / height as f32)
        .min(1.);
    let middle = POINT {
        x: (work.left + work.right - (width as f32 * size) as i32) / 2,
        y: (work.top + work.bottom - (height as f32 * size) as i32) / 2,
    };
    pin::keep_sized(image.original(), width, height, middle, scale, None, size)
}

#[test]
fn history_preserves_pixels_and_bounds_thumbnail() {
    let mut source = vec![0x123456; 640 * 240];
    let bytes = |pixels: &[u32]| {
        let dib = clip::marked_bitmap(pixels, 640, 240, &Ink::default());
        dib.into_iter()
            .flat_map(u32::to_le_bytes)
            .collect::<Vec<_>>()
    };
    let mut dib = bytes(&source);
    let (a, view) = decode(&dib).unwrap();
    assert_eq!((view.thumb_width, view.thumb_height), (320, 120));
    assert_eq!(a.original(), source);
    assert!(unsafe { otb_clip_same(&*a, &*decode(&dib).unwrap().0) });
    source[0] = 0x123457;
    assert!(!unsafe { otb_clip_same(&*a, &*decode(&bytes(&source)).unwrap().0) });
    assert!(decode(&dib[..dib.len() - 1]).is_none());
    dib[4..8].copy_from_slice(&i32::MAX.to_le_bytes());
    assert!(decode(&dib).is_none());
}

#[test]
fn history_large_flat_screenshot() {
    let source = vec![0x123456; 3840 * 2160];
    let dib = clip::marked_bitmap(&source, 3840, 2160, &Ink::default());
    let (image, preview) = decode(clip::bytes_of(&dib)).unwrap();
    assert_eq!((preview.thumb_width, preview.thumb_height), (256, 144));
    assert_eq!(unsafe { otb_clip_bytes(&*image) }, 129600);
    assert_eq!(image.bitmap(), dib);
}

#[test]
fn history_noisy_rgb_and_budget() {
    let source: Vec<u32> = (0..1024).collect();
    let dib = clip::marked_bitmap(&source, 32, 32, &Ink::default());
    let (image, _) = decode(clip::bytes_of(&dib)).unwrap();
    assert_eq!(unsafe { otb_clip_bytes(&*image) }, 3072);
    assert_eq!(image.original(), source);
    assert_eq!(image.bitmap(), dib);
    assert!(Stored::pack(&(0..6_000_000).collect::<Vec<_>>()).is_none());
}

#[test]
fn palette_rows_and_bounds() {
    for (bits, row) in [(1, 0x5fu32), (4, 0xaaaa0f01), (8, 0xaa000100)] {
        let mut dib = clip::bitmap_header(3, 2);
        dib[2] = 2;
        dib[3] = (bits << 16) | 1;
        dib[5] = 8;
        dib[8] = if bits == 1 { 0 } else { 2 };
        dib.extend([0xff123456, 0xabcdef, 0, row]);
        let read = |data: &[u32]| decode(clip::bytes_of(data));
        let a = 0x123456;
        let b = 0xabcdef;
        assert_eq!(read(&dib).unwrap().0.original(), [a, b, a, a, a, a]);
        dib[2] = (-2i32) as u32;
        assert_eq!(read(&dib).unwrap().0.original(), [a, a, a, a, b, a]);
        assert!(read(&dib[..13]).is_none());
        dib[8] = 257;
        assert!(read(&dib).is_none());
        dib[8] = 2;
        dib[4] = 1;
        assert!(read(&dib).is_none());
        if bits != 1 {
            dib[4] = 0;
            dib[13] = 0xff;
            assert!(read(&dib).is_none());
        }
    }
}

#[test]
fn palette_budget_and_restore() {
    let source: Vec<u32> = (0..65536).map(|i| i % 256).collect();
    let dib = clip::marked_bitmap(&source, 256, 256, &Ink::default());
    let (image, _) = decode(clip::bytes_of(&dib)).unwrap();
    assert_eq!(unsafe { otb_clip_bytes(&*image) }, 65536 + 1024);
    assert_eq!(image.original(), source);
    assert_eq!(image.bitmap(), dib);
}

#[test]
fn history_16bit_masks_and_padding() {
    let mut dib = clip::bitmap_header(1, 2);
    dib[2] = 2;
    dib[3] = (16 << 16) | 1;
    dib[5] = 8;
    dib.extend([0xaaaa001f, 0xbbbb7c00]);
    assert_eq!(
        decode(clip::bytes_of(&dib)).unwrap().0.original(),
        [0xff0000, 0xff]
    );
    dib.truncate(10);
    dib[4] = 3;
    dib.extend([0xf800, 0x7e0, 31, 0x07e0, 0xf800]);
    assert_eq!(
        decode(clip::bytes_of(&dib)).unwrap().0.original(),
        [0xff0000, 0xff00]
    );
    dib[10] = 0xffff;
    assert!(decode(clip::bytes_of(&dib)).is_none());
}

#[test]
fn ffi_null_pointers_are_safe() {
    unsafe {
        assert_eq!(otb_clip_bytes(core::ptr::null()), 0);
        assert!(!otb_clip_same(core::ptr::null(), core::ptr::null()));
        assert!(!otb_clip_restore(core::ptr::null(), HWND::default()));
        assert!(!otb_drag_image(core::ptr::null()));
        assert!(!otb_clip_display(core::ptr::null(), 0, 0));
    }
}
