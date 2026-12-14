use crate::shell::wide;
use base64::{Engine, engine::general_purpose::STANDARD};
use std::{
    collections::{HashMap, HashSet},
    mem::size_of,
    path::{Path, PathBuf},
    ptr::null_mut,
};
use windows_sys::Win32::{
    Graphics::Gdi::*,
    UI::{Shell::*, WindowsAndMessaging::*},
};

#[derive(Default)]
pub struct Icons(HashMap<PathBuf, String>);

impl Icons {
    pub fn retain(&mut self, visible: HashSet<&PathBuf>) {
        self.0.retain(|path, _| visible.contains(path));
    }
    pub fn get(&mut self, path: &Path) -> &str {
        self.0
            .entry(path.to_owned())
            .or_insert_with(|| extract(path).unwrap_or_default())
    }
}

fn extract(path: &Path) -> Option<String> {
    const N: i32 = 40;
    let mut info = SHFILEINFOW::default();
    let mut pixels = unsafe {
        if SHGetFileInfoW(
            wide(path).as_ptr(),
            0,
            &mut info,
            size_of::<SHFILEINFOW>() as u32,
            SHGFI_ICON | SHGFI_LARGEICON,
        ) == 0
            || info.hIcon.is_null()
        {
            return None;
        }
        let dc = CreateCompatibleDC(null_mut());
        let mut bm = BITMAPINFO::default();
        bm.bmiHeader = BITMAPINFOHEADER {
            biSize: size_of::<BITMAPINFOHEADER>() as u32,
            biWidth: N,
            biHeight: -N,
            biPlanes: 1,
            biBitCount: 32,
            ..Default::default()
        };
        let mut bytes = null_mut();
        let image = CreateDIBSection(dc, &bm, DIB_RGB_COLORS, &mut bytes, null_mut(), 0);
        let mut pixels = vec![];
        if !image.is_null() && !dc.is_null() && !bytes.is_null() {
            let before = SelectObject(dc, image);
            if DrawIconEx(dc, 0, 0, info.hIcon, N, N, 0, null_mut(), DI_NORMAL) != 0 {
                GdiFlush();
                pixels =
                    std::slice::from_raw_parts(bytes.cast::<u8>(), (N * N * 4) as usize).to_vec();
            }
            SelectObject(dc, before);
        }
        DeleteObject(image);
        DeleteDC(dc);
        DestroyIcon(info.hIcon);
        pixels
    };
    if !pixels.chunks_exact(4).any(|p| p[3] != 0) {
        return None;
    }
    for p in pixels.chunks_exact_mut(4) {
        p.swap(0, 2);
        let a = p[3] as u32;
        if (1..255).contains(&a) {
            for c in &mut p[..3] {
                *c = ((*c as u32 * 255) / a).min(255) as u8;
            }
        }
    }
    let mut png = vec![];
    let mut encoder = png::Encoder::new(&mut png, N as u32, N as u32);
    encoder.set_color(png::ColorType::Rgba);
    encoder.set_depth(png::BitDepth::Eight);
    encoder
        .write_header()
        .ok()?
        .write_image_data(&pixels)
        .ok()?;
    Some(format!("data:image/png;base64,{}", STANDARD.encode(png)))
}
