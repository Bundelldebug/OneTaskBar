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

use std::sync::mpsc;
use windows::Win32::UI::{Controls::IImageList, Shell::SHGetImageList};

pub struct Icons {
    cache: HashMap<PathBuf, String>,
    send: Option<mpsc::SyncSender<PathBuf>>,
    receive: mpsc::Receiver<(PathBuf, String)>,
    stopping: std::sync::Arc<std::sync::atomic::AtomicBool>,
    worker: Option<std::thread::JoinHandle<()>>,
}
impl Icons {
    pub fn new(verify: bool) -> Self {
        let (tx, input) = mpsc::sync_channel::<PathBuf>(128);
        let (output, receive) = mpsc::channel();
        let stopping = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
        let closed = stopping.clone();
        let worker = (!verify).then(|| {
            std::thread::spawn(move || {
                use windows_sys::Win32::System::Com::*;
                unsafe {
                    CoInitializeEx(null_mut(), COINIT_APARTMENTTHREADED as u32);
                }
                while let Ok(path) = input.recv() {
                    if closed.load(std::sync::atomic::Ordering::Relaxed) {
                        break;
                    }
                    let image = extract(&path).unwrap_or_default();
                    if output.send((path, image)).is_err() {
                        break;
                    }
                }
                unsafe {
                    CoUninitialize();
                }
            })
        });
        Self {
            cache: HashMap::new(),
            send: (!verify).then_some(tx),
            receive,
            worker,
            stopping,
        }
    }
    pub fn retain(&mut self, visible: HashSet<&PathBuf>) {
        self.cache.retain(|path, _| visible.contains(path));
    }
    pub fn drain(&mut self) -> bool {
        let mut changed = false;
        while let Ok((path, image)) = self.receive.try_recv() {
            if let Some(entry) = self.cache.get_mut(&path) {
                *entry = image;
                changed = true;
            }
        }
        changed
    }
    pub fn get(&mut self, path: &Path) -> &str {
        if !self.cache.contains_key(path) {
            let image = if let Some(tx) = self.send.as_ref() {
                if tx.try_send(path.to_owned()).is_err() {
                    return "";
                }
                String::new()
            } else {
                extract(path).unwrap_or_default()
            };
            self.cache.insert(path.to_owned(), image);
        }
        &self.cache[path]
    }
}
impl Drop for Icons {
    fn drop(&mut self) {
        self.stopping
            .store(true, std::sync::atomic::Ordering::Relaxed);
        self.send.take();
        if let Some(t) = self.worker.take() {
            let _ = t.join();
        }
    }
}

// Filter premultiplied pixels before unpremultiplication to avoid dark fringes.
fn downsample(source: &[u8], n: usize) -> Vec<u8> {
    let mut out = vec![0; 64 * 64 * 4];
    let scale = n / 64;
    for y in 0..64 {
        for x in 0..64 {
            let mut sum = [0usize; 4];
            for dy in 0..scale {
                for dx in 0..scale {
                    let at = ((y * scale + dy) * n + x * scale + dx) * 4;
                    for c in 0..4 {
                        sum[c] += source[at + c] as usize;
                    }
                }
            }
            for c in 0..4 {
                out[(y * 64 + x) * 4 + c] = ((sum[c] + scale * scale / 2) / (scale * scale)) as u8;
            }
        }
    }
    out
}
#[test]
fn edge_coverage_is_fractional() {
    let mut src = vec![0; 256 * 256 * 4];
    src[..4].copy_from_slice(&[0, 0, 255, 255]);
    assert_eq!(&downsample(&src, 256)[..4], &[0, 0, 16, 16]);
}

fn extract(path: &Path) -> Option<String> {
    const N: i32 = 256;
    let mut info = SHFILEINFOW::default();
    let mut pixels = unsafe {
        if SHGetFileInfoW(
            wide(path).as_ptr(),
            0,
            &mut info,
            size_of::<SHFILEINFOW>() as u32,
            SHGFI_SYSICONINDEX,
        ) == 0
        {
            return None;
        }
        let list: IImageList = SHGetImageList(SHIL_JUMBO as i32).ok()?;
        info.hIcon = list.GetIcon(info.iIcon, 1).ok()?.0;
        let dc = CreateCompatibleDC(null_mut());
        let bm = BITMAPINFO {
            bmiHeader: BITMAPINFOHEADER {
                biSize: size_of::<BITMAPINFOHEADER>() as u32,
                biWidth: N,
                biHeight: -N,
                biPlanes: 1,
                biBitCount: 32,
                ..Default::default()
            },
            ..Default::default()
        };
        let mut bytes = null_mut();
        let image = CreateDIBSection(dc, &bm, DIB_RGB_COLORS, &mut bytes, null_mut(), 0);
        let mut pixels = vec![];
        if !image.is_null() && !dc.is_null() && !bytes.is_null() {
            let before = SelectObject(dc, image);
            if DrawIconEx(dc, 0, 0, info.hIcon, N, N, 0, null_mut(), DI_NORMAL) != 0 {
                GdiFlush();
                let src = std::slice::from_raw_parts(bytes.cast::<u8>(), (N * N * 4) as usize);
                // A shell provider can put a 32px fallback in a mostly empty jumbo bitmap.
                let mut bounds = [256, 256, 0, 0];
                for (i, p) in src.as_chunks::<4>().0.iter().enumerate() {
                    if p[3] > 8 {
                        bounds[0] = bounds[0].min(i % 256);
                        bounds[1] = bounds[1].min(i / 256);
                        bounds[2] = bounds[2].max(i % 256);
                        bounds[3] = bounds[3].max(i / 256);
                    }
                }
                if bounds[2] < bounds[0] + 128
                    && bounds[3] < bounds[1] + 128
                    && let Ok(small) = SHGetImageList::<IImageList>(SHIL_EXTRALARGE as i32)
                        .and_then(|v| v.GetIcon(info.iIcon, 1))
                {
                    std::ptr::write_bytes(bytes, 0, (N * N * 4) as usize);
                    DrawIconEx(dc, 0, 0, small.0, N, N, 0, null_mut(), DI_NORMAL);
                    DestroyIcon(small.0);
                    GdiFlush();
                }
                pixels = downsample(
                    std::slice::from_raw_parts(bytes.cast(), (N * N * 4) as usize),
                    N as usize,
                );
            }
            SelectObject(dc, before);
        }
        DeleteObject(image);
        DeleteDC(dc);
        DestroyIcon(info.hIcon);
        pixels
    };
    if !pixels.as_chunks::<4>().0.iter().any(|p| p[3] != 0) {
        return None;
    }
    for p in pixels.as_chunks_mut::<4>().0 {
        p.swap(0, 2);
        let a = p[3] as u32;
        if (1..255).contains(&a) {
            for c in &mut p[..3] {
                *c = ((*c as u32 * 255) / a).min(255) as u8;
            }
        }
    }
    let mut png = vec![];
    let mut encoder = png::Encoder::new(&mut png, 64, 64);
    encoder.set_color(png::ColorType::Rgba);
    encoder.set_depth(png::BitDepth::Eight);
    encoder
        .write_header()
        .ok()?
        .write_image_data(&pixels)
        .ok()?;
    Some(format!("data:image/png;base64,{}", STANDARD.encode(png)))
}
