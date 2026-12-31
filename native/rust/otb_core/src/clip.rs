//! What goes onto the clipboard, and what the clipboard history can do with an entry.

use crate::answers::hex_colour;
use crate::ffi::{list, say, slice, string, wide, OtbText};
use core::mem::size_of;
use windows::core::{Owned, PCWSTR};
use windows::Win32::Foundation::{HANDLE, HGLOBAL, LPARAM, POINT};
use windows::Win32::Globalization::{
    FindNLSStringEx, LCMapStringEx, FIND_FROMSTART, LCMAP_LINGUISTIC_CASING, LCMAP_LOWERCASE, LCMAP_UPPERCASE, LINGUISTIC_IGNORECASE,
};
use windows::Win32::Graphics::Gdi::{BITMAPINFOHEADER, BI_RGB};
use windows::Win32::System::DataExchange::{CloseClipboard, EmptyClipboard, GetClipboardData, OpenClipboard, RegisterClipboardFormatW, SetClipboardData};
use windows::Win32::System::Memory::{GlobalAlloc, GlobalLock, GlobalSize, GlobalUnlock, GMEM_MOVEABLE};
use windows::Win32::System::Ole::{CF_DIB, CF_HDROP, CF_UNICODETEXT};
use windows::Win32::UI::Shell::DROPFILES;

/// Open for as long as it is kept.
struct Clipboard;

impl Clipboard {
    /// To read from: what it holds stays.
    fn take_as_is() -> Option<Clipboard> {
        unsafe { OpenClipboard(None).ok()? };
        Some(Clipboard)
    }

    fn take() -> Option<Clipboard> {
        unsafe { OpenClipboard(None).ok()? };
        let open = Clipboard;
        unsafe { EmptyClipboard().ok()? };
        Some(open)
    }

    /// The clipboard owns the memory once it is taken; otherwise it is freed here.
    fn put(&self, format: u32, bytes: &[u8]) -> bool {
        unsafe {
            let Ok(memory) = GlobalAlloc(GMEM_MOVEABLE, bytes.len().max(1)) else { return false };
            let memory: Owned<HGLOBAL> = Owned::new(memory);
            let into = GlobalLock(*memory);
            if into.is_null() {
                return false;
            }
            core::ptr::copy_nonoverlapping(bytes.as_ptr(), into as *mut u8, bytes.len());
            let _ = GlobalUnlock(*memory);
            let taken = SetClipboardData(format, Some(HANDLE(memory.0))).is_ok();
            if taken {
                core::mem::forget(memory);
            }
            taken
        }
    }
}

impl Drop for Clipboard {
    fn drop(&mut self) {
        let _ = unsafe { CloseClipboard() };
    }
}

/// The picture the clipboard holds, as 0xRRGGBB from the top row down.
pub fn picture() -> Option<(Vec<u32>, i32, i32)> {
    let open = Clipboard::take_as_is()?;
    unsafe {
        let memory = HGLOBAL(GetClipboardData(CF_DIB.0 as u32).ok()?.0);
        let size = GlobalSize(memory);
        let from = GlobalLock(memory) as *const u8;
        if from.is_null() {
            return None;
        }
        let made = pixels_of(core::slice::from_raw_parts(from, size));
        let _ = GlobalUnlock(memory);
        drop(open);
        made
    }
}

/// A device independent bitmap of 24 or 32 bits a pixel; others are not what a screenshot is.
pub(crate) fn pixels_of(bytes: &[u8]) -> Option<(Vec<u32>, i32, i32)> {
    // 32M pixels (~128 MiB as u32) accommodates multi-4K captures while blocking 16384x16384 1 GiB OOM allocations.
    const MAX_DIB_PIXELS: u64 = 33_554_432;
    let word = |at: usize| bytes.get(at..at + 4).map(|b| i32::from_le_bytes([b[0], b[1], b[2], b[3]]));
    let (header, width, height, bits, packed) = (word(0)? as usize, word(4)?, word(8)?, i32::from(u16::from_le_bytes([*bytes.get(14)?, *bytes.get(15)?])), word(16)?);
    let tall = height.checked_abs()?;
    if header < 40 || width <= 0 || tall == 0 || width > 16384 || tall > 16384 || !(bits == 24 || bits == 32) || !(packed == 0 || (packed == 3 && bits == 32)) {
        return None;
    }
    let total_pixels = u64::from(width as u32).saturating_mul(u64::from(tall as u32));
    if total_pixels > MAX_DIB_PIXELS {
        return None;
    }
    // Colour masks follow the short header only.
    let start = header.checked_add(if packed == 3 && header == 40 { 12 } else { 0 })?;
    let step = bits as usize / 8;
    let row = (width as usize).checked_mul(step)?.div_ceil(4).checked_mul(4)?;
    let body = bytes.get(start..start.checked_add(row.checked_mul(tall as usize)?)?)?;
    let mut pixels = Vec::with_capacity(total_pixels as usize);
    for y in 0..tall as usize {
        let line = &body[if height > 0 { tall as usize - 1 - y } else { y } * row..];
        pixels.extend((0..width as usize).map(|x| u32::from(line[x * step]) | u32::from(line[x * step + 1]) << 8 | u32::from(line[x * step + 2]) << 16));
    }
    Some((pixels, width, tall))
}

/// The text the clipboard holds.
pub fn text_now() -> Option<String> {
    let _clipboard = Clipboard::take_as_is()?;
    unsafe {
        let data = GetClipboardData(CF_UNICODETEXT.0.into()).ok()?;
        let memory = HGLOBAL(data.0);
        let at = GlobalLock(memory) as *const u16;
        if at.is_null() {
            return None;
        }
        let text = crate::ffi::filled(slice(at, GlobalSize(memory) / 2));
        let _ = GlobalUnlock(memory);
        Some(text)
    }
}

pub(crate) fn bytes_of<T: Copy>(items: &[T]) -> &[u8] {
    unsafe { core::slice::from_raw_parts(items.as_ptr() as *const u8, core::mem::size_of_val(items)) }
}

/// `secret` keeps it out of the clipboard histories, this app's and Windows', and off the cloud clipboard.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_copy_text(text: *const u16, len: usize, secret: bool) -> bool {
    let words: Vec<u16> = slice(text, len).iter().copied().chain([0]).collect();
    let Some(clipboard) = Clipboard::take() else { return false };
    if secret {
        // The rules first: without them the text is not put there at all.
        for rule in ["ExcludeClipboardContentFromMonitorProcessing", "CanIncludeInClipboardHistory", "CanUploadToCloudClipboard"] {
            let format = RegisterClipboardFormatW(PCWSTR(wide(rule).as_ptr()));
            if format == 0 || !clipboard.put(format, &0u32.to_ne_bytes()) {
                return false;
            }
        }
    }
    clipboard.put(CF_UNICODETEXT.0.into(), bytes_of(&words))
}

/// Files as Explorer copies them, to paste into a folder or a message.
///
/// # Safety
/// `paths` holds `len` units: the paths, each ended by a zero.
#[no_mangle]
pub unsafe extern "C" fn otb_copy_files(paths: *const u16, len: usize) -> bool {
    let paths = list(paths, len);
    if paths.is_empty() {
        return false;
    }
    let head = DROPFILES { pFiles: size_of::<DROPFILES>() as u32, pt: POINT::default(), fNC: false.into(), fWide: true.into() };
    let mut bytes = core::slice::from_raw_parts(&head as *const DROPFILES as *const u8, size_of::<DROPFILES>()).to_vec();
    for path in &paths {
        bytes.extend(bytes_of(path));
        bytes.extend([0, 0]);
    }
    bytes.extend([0, 0]);
    Clipboard::take().is_some_and(|clipboard| clipboard.put(CF_HDROP.0.into(), &bytes))
}

// A negative DIB height preserves top-down row order without a second image buffer.
pub(crate) fn bitmap_header(width: i32, height: i32) -> Vec<u32> {
    let count = (width * height) as usize;
    let head = BITMAPINFOHEADER {
        biSize: size_of::<BITMAPINFOHEADER>() as u32,
        biWidth: width,
        biHeight: -height,
        biPlanes: 1,
        biBitCount: 32,
        biCompression: BI_RGB.0,
        biSizeImage: (count * 4) as u32,
        ..Default::default()
    };
    let mut pixels = Vec::with_capacity(count + 10);
    pixels.extend(bytes_of(&[head]).chunks_exact(4).map(|word| u32::from_le_bytes(word.try_into().unwrap())));
    pixels
}

pub fn marked_bitmap(source: &[u32], width: i32, height: i32, ink: &crate::ink::Ink) -> Vec<u32> {
    let mut pixels = bitmap_header(width, height);
    let start = pixels.len();
    pixels.extend(source.iter().map(|rgb| rgb | 0xff000000));
    ink.paint(&mut pixels[start..], width, height, 1.);
    pixels
}

pub fn copy_bitmap(owner: windows::Win32::Foundation::HWND, bitmap: &[u32]) -> bool {
    unsafe {
        if OpenClipboard(Some(owner)).is_err() {
            return false;
        }
        let clipboard = Clipboard;
        EmptyClipboard().is_ok() && clipboard.put(CF_DIB.0.into(), bytes_of(bitmap))
    }
}

#[test]
fn annotated_image_roundtrip() {
    let mut ink = crate::ink::Ink::default();
    ink.begin(4, (0,0));
    ink.finish();
    let source: Vec<u32> = (0..24).collect();
    let (pixels,w,h) = pixels_of(bytes_of(&marked_bitmap(&source, 6, 4, &ink))).unwrap();
    assert_eq!((w,h),(6,4));
    assert_eq!(pixels[0],0xff394d);
    assert_eq!(pixels[23],23);
    assert_eq!(source[0],0);
}

/// A black and white picture, `side` by `side`.
pub fn put_picture(side: i32, dark: impl Fn(i32, i32) -> bool) -> bool {
    let pixels: Vec<u32> = (0..side).rev().flat_map(|y| (0..side).map(move |x| (x, y))).map(|(x, y)| if dark(x, y) { 0xFF00_0000 } else { 0xFFFF_FFFF }).collect();
    let head = BITMAPINFOHEADER {
        biSize: size_of::<BITMAPINFOHEADER>() as u32,
        biWidth: side,
        biHeight: side,
        biPlanes: 1,
        biBitCount: 32,
        biCompression: BI_RGB.0,
        biSizeImage: (pixels.len() * 4) as u32,
        ..Default::default()
    };
    let bytes = [bytes_of(&[head]), bytes_of(&pixels)].concat();
    Clipboard::take().is_some_and(|clipboard| clipboard.put(CF_DIB.0.into(), &bytes))
}

// ---- an entry of the history ----

/// The web address when the whole text is one (http or https).
pub(crate) fn link(text: &str) -> Option<&str> {
    let address = text.trim();
    let body = ["https://", "http://"].iter().find_map(|scheme| address.get(..scheme.len()).filter(|start| start.eq_ignore_ascii_case(scheme)).map(|_| &address[scheme.len()..]))?;
    let whole = address.len() <= 2000 && body.starts_with(char::is_alphanumeric) && !address.contains(|c: char| c <= ' ' || c.is_whitespace() || "\"<>".contains(c));
    whole.then_some(address)
}

/// How long a text is, when its card shows only the beginning: "12줄 · 340자".
fn extent(text: &str, lang: i32) -> String {
    let all = text.trim();
    let (lines, letters) = (all.matches('\n').count() + 1, all.chars().count());
    if lines < 3 && letters < 80 {
        return String::new();
    }
    let letters = format!("{letters}{}", say(lang, ["자", " characters", "文字", "个字符"]));
    if lines < 2 {
        letters
    } else {
        format!("{lines}{}  ·  {letters}", say(lang, ["줄", " lines", "行", "行"]))
    }
}

fn one_line(text: &str) -> String {
    text.split(['\r', '\n', '\t', ' ']).filter(|word| !word.is_empty()).collect::<Vec<_>>().join(" ")
}

/// In capitals or small letters, as the user's language writes them.
fn cased(text: &[u16], capitals: bool) -> Option<Vec<u16>> {
    if text.is_empty() {
        return None;
    }
    let how = LCMAP_LINGUISTIC_CASING | if capitals { LCMAP_UPPERCASE } else { LCMAP_LOWERCASE };
    unsafe {
        let size = LCMapStringEx(PCWSTR::null(), how, text, None, None, None, LPARAM(0));
        let mut out = vec![0u16; usize::try_from(size).ok()?];
        (LCMapStringEx(PCWSTR::null(), how, text, Some(&mut out), None, None, LPARAM(0)) > 0).then_some(out)
    }
}

/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_link(text: *const u16, len: usize) -> OtbText {
    link(&string(text, len)).map_or(OtbText::EMPTY, Into::into)
}

/// A colour written as #RGB or #RRGGBB: 0xRRGGBB, or -1.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_colour(text: *const u16, len: usize) -> i32 {
    // Long entries are not colours: they are not looked through.
    if len > 40 { -1 } else { hex_colour(string(text, len).trim()).unwrap_or(-1) }
}

/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_extent(text: *const u16, len: usize, lang: i32) -> OtbText {
    extent(&string(text, len), lang).into()
}

/// A web address without what only tells its site where the visitor came from. None for any other text, and for an
/// address that has nothing of the kind.
fn plain_link(text: &str) -> Option<String> {
    let address = link(text)?;
    let (rest, fragment) = address.split_once('#').map_or((address, None), |(rest, fragment)| (rest, Some(fragment)));
    let (page, query) = rest.split_once('?')?;
    let host = page.split("//").nth(1)?.split('/').next()?.to_ascii_lowercase();
    let of = |site: &str| host == site || host.ends_with(&format!(".{site}"));
    let follows = |part: &&str| {
        let name = part.split('=').next().unwrap_or_default().to_ascii_lowercase();
        name.starts_with("utm_")
            || ["fbclid", "gclid", "gbraid", "wbraid", "msclkid", "dclid", "yclid", "twclid", "ttclid", "igshid", "igsh", "mc_cid", "mc_eid", "_hsenc", "_hsmi", "ref_src", "ref_url", "vero_id"].contains(&name.as_str())
            // Short names that mean something else on other sites.
            || name == "si" && (of("youtube.com") || of("youtu.be") || of("spotify.com"))
            || name == "feature" && of("youtube.com")
            || (name == "s" || name == "t") && (of("x.com") || of("twitter.com")) && page.contains("/status/")
    };
    let parts: Vec<&str> = query.split('&').filter(|part| !part.is_empty()).collect();
    let kept: Vec<&str> = parts.iter().filter(|part| !follows(part)).copied().collect();
    if kept.len() == parts.len() {
        return None;
    }
    let mut made = page.to_string();
    if !kept.is_empty() {
        made = format!("{made}?{}", kept.join("&"));
    }
    Some(fragment.map_or(made.clone(), |fragment| format!("{made}#{fragment}")))
}

/// The text as the right-click menu pastes it: 0 on one line, 1 in capitals, 2 in small letters, 3 an address without
/// what follows its visitor.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_shape(text: *const u16, len: usize, shape: i32) -> OtbText {
    let units = slice(text, len);
    match shape {
        0 => one_line(&String::from_utf16_lossy(units)).into(),
        3 => plain_link(&String::from_utf16_lossy(units)).map_or_else(|| OtbText::wide(units.to_vec()), Into::into),
        _ => OtbText::wide(cased(units, shape == 1).unwrap_or_else(|| units.to_vec())),
    }
}

/// Where `asked` is in `text`, whatever the case, as the user's language compares them; -1 when it is not. `found` gets
/// the length of what matched.
///
/// # Safety
/// The pointers hold as many units as said; `found` may be null.
#[no_mangle]
pub unsafe extern "C" fn otb_find_text(text: *const u16, len: usize, asked: *const u16, asked_len: usize, found: *mut i32) -> i32 {
    let (text, asked) = (slice(text, len), slice(asked, asked_len));
    if text.is_empty() || asked.is_empty() {
        return -1;
    }
    let mut length = 0;
    let at = FindNLSStringEx(PCWSTR::null(), FIND_FROMSTART | LINGUISTIC_IGNORECASE.0, text, asked, Some(&mut length), None, None, LPARAM(0));
    if let Some(found) = found.as_mut() {
        *found = length;
    }
    if at >= 0 && length > 0 { at } else { -1 }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn screenshots_are_read() {
        let mut dib = Vec::new();
        for word in [40i32, 2, 2, 1 | 24 << 16, 0, 0, 0, 0, 0, 0] {
            dib.extend(word.to_le_bytes());
        }
        // The lower row first, each one filled up to four bytes.
        dib.extend([1, 2, 3, 4, 5, 6, 0, 0, 7, 8, 9, 10, 11, 12, 0, 0]);
        assert_eq!(pixels_of(&dib), Some((vec![0x090807, 0x0C0B0A, 0x030201, 0x060504], 2, 2)));
        assert_eq!(pixels_of(&dib[..50]), None);
        assert_eq!(pixels_of(&[]), None);
    }

    #[test]
    fn addresses_without_followers() {
        let plain = |text: &str| super::plain_link(text);
        assert_eq!(plain("https://youtu.be/abc?si=x1&t=30").as_deref(), Some("https://youtu.be/abc?t=30"));
        assert_eq!(plain("https://a.com/p?utm_source=n&id=3&fbclid=9#top").as_deref(), Some("https://a.com/p?id=3#top"));
        assert_eq!(plain("https://x.com/a/status/1?s=20&t=q").as_deref(), Some("https://x.com/a/status/1"));
        assert!(["https://a.com/p?id=3", "https://a.com/?si=1", "https://a.com/utm_source=1", "see https://a.com?utm_a=1", "utm_source=1"].iter().all(|text| plain(text).is_none()));
    }

    #[test]
    fn links() {
        for text in ["https://example.com/a?b=c", "  HTTP://example.com\r\n", "https://한글.kr"] {
            assert_eq!(link(text), Some(text.trim()), "{text}");
        }
        for text in ["example.com", "https://", "https://a b", "보기: https://example.com", "javascript:alert(1)", "https:///x", "ftp://a", "가나다라마바사", "https://a\"b"] {
            assert_eq!(link(text), None, "{text}");
        }
    }

    #[test]
    fn shapes() {
        assert_eq!(one_line("  a\r\n b\t\tc "), "a b c");
        let units: Vec<u16> = "Straße 가".encode_utf16().collect();
        assert_eq!(String::from_utf16_lossy(&cased(&units, false).unwrap()), "straße 가");
        assert_eq!(cased(&[], true), None);
    }

    #[test]
    fn extents() {
        assert_eq!(extent("짧은 글", 0), "");
        assert_eq!(extent("a\nb\nc", 0), "3줄  ·  5자");
        assert_eq!(extent(&"x".repeat(90), 1), "90 characters");
    }

    #[test]
    fn finding() {
        let find = |text: &str, asked: &str| {
            let (text, asked): (Vec<u16>, Vec<u16>) = (text.encode_utf16().collect(), asked.encode_utf16().collect());
            unsafe { otb_find_text(text.as_ptr(), text.len(), asked.as_ptr(), asked.len(), core::ptr::null_mut()) }
        };
        assert_eq!((find("분기 Report", "report"), find("abc", "d"), find("", "a"), find("a", "")), (3, -1, -1, -1));
    }

    #[test]
    fn dib_rejects_short_header_and_huge_dimensions() {
        let mut core = vec![0u8; 64];
        core[0..4].copy_from_slice(&12i32.to_le_bytes());
        core[4..8].copy_from_slice(&2i32.to_le_bytes());
        core[8..12].copy_from_slice(&2i32.to_le_bytes());
        core[14..16].copy_from_slice(&24u16.to_le_bytes());
        assert!(pixels_of(&core).is_none());

        let mut huge = vec![0u8; 40];
        huge[0..4].copy_from_slice(&40i32.to_le_bytes());
        huge[4..8].copy_from_slice(&16384i32.to_le_bytes());
        huge[8..12].copy_from_slice(&16384i32.to_le_bytes());
        huge[14..16].copy_from_slice(&32u16.to_le_bytes());
        assert!(pixels_of(&huge).is_none());
    }
}
