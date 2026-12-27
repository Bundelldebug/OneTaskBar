//! In-memory image entries. The panel holds one shared owner per entry.
//! No clipboard handles or pointers into clipboard memory escape the reader.
use crate::{clip, ink::Ink, pick::scale_at, pin};
use windows::Win32::Foundation::{HWND, POINT};

pub struct Image {
    pixels: Vec<u32>,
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

fn decode(dib: &[u8]) -> Option<(Box<Image>, Preview)> {
    let head = dib.get(..40)?;
    let word = |i: usize| i32::from_le_bytes(head[i..i + 4].try_into().unwrap());
    let (w, h) = (word(4), word(8).checked_abs()?);
    if !matches!(word(0), 40 | 52 | 56 | 108 | 124)
        || word(12) & 65535 != 1
        || w <= 0
        || h <= 0
        || i64::from(w) * i64::from(h) > 4 * 1024 * 1024
        || word(32) != 0
    {
        return None;
    }
    // The RGB reader assumes conventional BGR byte order.
    if word(16) == 3 && dib.get(40..52)? != [0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0] {
        return None;
    }
    let (pixels, width, height) = clip::pixels_of(dib)?;
    let ratio = (320. / width as f32).min(144. / height as f32).min(1.);
    let thumb = pin::shrunk(&pixels, width, height, ratio);
    let view = Preview {
        width,
        height,
        thumb_width: (width as f32 * ratio).round().max(1.) as i32,
        thumb_height: (height as f32 * ratio).round().max(1.) as i32,
        pixels: thumb.as_ptr(),
    };
    Some((
        Box::new(Image {
            pixels,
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
    if data.is_null() || out.is_null() || len > 17 * 1024 * 1024 {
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
pub extern "C" fn otb_clip_same(a: &Image, b: &Image) -> bool {
    a.width == b.width && a.height == b.height && a.thumb == b.thumb && a.pixels == b.pixels
}

#[no_mangle]
pub extern "C" fn otb_clip_restore(image: &Image, owner: HWND) -> bool {
    let dib = clip::marked_bitmap(&image.pixels, image.width, image.height, &Ink::default());
    clip::copy_bitmap(owner, &dib)
}

#[no_mangle]
pub extern "C" fn otb_drag_image(image: &Image) -> bool {
    let dib = clip::marked_bitmap(&image.pixels, image.width, image.height, &Ink::default());
    crate::outbound::image(&dib, false)
}

#[no_mangle]
pub extern "C" fn otb_clip_display(image: &Image, x: i32, y: i32) -> bool {
    let (scale, work) = scale_at(POINT { x, y });
    let (width, height) = (image.width, image.height);
    let size = (0.8 * (work.right - work.left) as f32 / width as f32)
        .min(0.8 * (work.bottom - work.top) as f32 / height as f32)
        .min(1.);
    let middle = POINT {
        x: (work.left + work.right - (width as f32 * size) as i32) / 2,
        y: (work.top + work.bottom - (height as f32 * size) as i32) / 2,
    };
    pin::keep_sized(
        image.pixels.clone(),
        width,
        height,
        middle,
        scale,
        None,
        size,
    )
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
    assert_eq!(a.pixels, source);
    assert!(otb_clip_same(&a, &decode(&dib).unwrap().0));
    source[0] = 0x123457;
    assert!(!otb_clip_same(&a, &decode(&bytes(&source)).unwrap().0));
    assert!(decode(&dib[..dib.len() - 1]).is_none());
    dib[4..8].copy_from_slice(&i32::MAX.to_le_bytes());
    assert!(decode(&dib).is_none());
}
