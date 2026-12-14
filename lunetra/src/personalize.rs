use std::{
    ffi::OsString, os::windows::ffi::OsStringExt, path::PathBuf, ptr::null, time::SystemTime,
};
use windows::{
    Win32::{Foundation::GENERIC_READ, Graphics::Imaging::*, System::Com::*},
    core::PCWSTR,
};
use windows_sys::Win32::{Graphics::Dwm::DwmGetColorizationColor, UI::WindowsAndMessaging::*};

type Rgb = [u8; 3];
#[derive(Default)]
pub struct Wallpaper {
    file: Option<(PathBuf, Option<SystemTime>)>,
    color: Option<Rgb>,
}

// Score coherent clusters instead of averaging unrelated colors into gray.
fn dominant(rgb: &[u8]) -> Option<Rgb> {
    let mut bins = [[0u32; 4]; 512];
    for p in rgb.as_chunks::<3>().0 {
        let hi = *p.iter().max()? as u32;
        let lo = *p.iter().min()? as u32;
        let bin = ((p[0] as usize >> 5) << 6) | ((p[1] as usize >> 5) << 3) | (p[2] as usize >> 5);
        let score = if hi < 24 || lo > 230 {
            1
        } else {
            8 + (hi - lo) / 4
        };
        bins[bin][3] += score;
        for c in 0..3 {
            bins[bin][c] += p[c] as u32 * score;
        }
    }
    let best = bins.iter().max_by_key(|b| b[3])?;
    (best[3] != 0).then(|| std::array::from_fn(|i| (best[i] / best[3]) as u8))
}

fn decode(path: &PathBuf) -> windows::core::Result<Rgb> {
    unsafe {
        let factory: IWICImagingFactory =
            CoCreateInstance(&CLSID_WICImagingFactory, None, CLSCTX_INPROC_SERVER)?;
        let file = crate::shell::wide(path);
        let decoder = factory.CreateDecoderFromFilename(
            PCWSTR(file.as_ptr()),
            None,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
        )?;
        let frame = decoder.GetFrame(0)?;
        let scaler = factory.CreateBitmapScaler()?;
        scaler.Initialize(&frame, 64, 48, WICBitmapInterpolationModeFant)?;
        let converter = factory.CreateFormatConverter()?;
        converter.Initialize(
            &scaler,
            &GUID_WICPixelFormat24bppRGB,
            WICBitmapDitherTypeNone,
            None,
            0.,
            WICBitmapPaletteTypeCustom,
        )?;
        let mut pixels = [0; 64 * 48 * 3];
        converter.CopyPixels(null(), 64 * 3, &mut pixels)?;
        Ok(dominant(&pixels).unwrap_or([101, 67, 186]))
    }
}

impl Wallpaper {
    pub fn sample(&mut self) -> Option<Rgb> {
        let mut path = [0u16; 1024];
        let found = unsafe {
            SystemParametersInfoW(
                SPI_GETDESKWALLPAPER,
                path.len() as u32,
                path.as_mut_ptr().cast(),
                0,
            )
        };
        if found != 0 && path[0] != 0 {
            let n = path.iter().position(|c| *c == 0).unwrap_or(path.len());
            let path = PathBuf::from(OsString::from_wide(&path[..n]));
            let key = (
                path.clone(),
                path.metadata().and_then(|m| m.modified()).ok(),
            );
            if self.file.as_ref() != Some(&key) || self.color.is_none() {
                self.color = decode(&path).ok();
                self.file = Some(key);
            }
            if self.color.is_some() {
                return self.color;
            }
        }
        let mut color = 0u32;
        let mut opaque = 0;
        (unsafe { DwmGetColorizationColor(&mut color, &mut opaque) } >= 0).then_some([
            (color >> 16) as u8,
            (color >> 8) as u8,
            color as u8,
        ])
    }
}

#[test]
fn samples_embedded_artwork() {
    unsafe {
        CoInitializeEx(None, COINIT_MULTITHREADED).ok().unwrap();
    }
    let rgb =
        decode(&PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("assets/Logo150.png")).unwrap();
    unsafe {
        CoUninitialize();
    }
    assert_ne!(rgb, [0, 0, 0]);
}

#[test]
fn palette_uses_chromatic_region_and_preserves_neutrals() {
    let mut pixels = [238, 238, 238].repeat(100);
    pixels.extend([15, 152, 91].repeat(35));
    assert_eq!(dominant(&pixels), Some([15, 152, 91]));
    assert_eq!(dominant(&[88, 88, 88]), Some([88, 88, 88]));
    assert_eq!(dominant(&[]), None);
}
