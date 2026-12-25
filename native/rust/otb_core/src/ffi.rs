//! Texts across the C ABI: UTF-16, as Windows and the C++ side keep them.

/// A text made here. The C++ side copies it and gives it back to `otb_text_free`.
#[repr(C)]
pub struct OtbText {
    ptr: *mut u16,
    len: usize,
}

impl OtbText {
    pub const EMPTY: OtbText = OtbText { ptr: core::ptr::null_mut(), len: 0 };

    pub fn wide(text: Vec<u16>) -> OtbText {
        if text.is_empty() {
            return OtbText::EMPTY;
        }
        let kept = text.into_boxed_slice();
        let len = kept.len();
        OtbText { ptr: Box::into_raw(kept) as *mut u16, len }
    }
}

impl From<&str> for OtbText {
    fn from(text: &str) -> Self {
        OtbText::wide(text.encode_utf16().collect())
    }
}

impl From<String> for OtbText {
    fn from(text: String) -> Self {
        text.as_str().into()
    }
}

/// # Safety
/// `text` comes from this library and is given back once.
#[no_mangle]
pub unsafe extern "C" fn otb_text_free(text: OtbText) {
    if !text.ptr.is_null() {
        drop(Box::from_raw(core::ptr::slice_from_raw_parts_mut(text.ptr, text.len)));
    }
}

/// # Safety
/// `ptr` holds `len` items, or `len` is 0.
pub unsafe fn slice<'a, T>(ptr: *const T, len: usize) -> &'a [T] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        core::slice::from_raw_parts(ptr, len)
    }
}

/// # Safety
/// As `slice`.
pub unsafe fn string(ptr: *const u16, len: usize) -> String {
    String::from_utf16_lossy(slice(ptr, len))
}

/// Several texts in one, each ended by a zero.
///
/// # Safety
/// As `slice`.
pub unsafe fn list(ptr: *const u16, len: usize) -> Vec<Vec<u16>> {
    slice(ptr, len).split(|c| *c == 0).filter(|part| !part.is_empty()).map(|part| part.to_vec()).collect()
}

/// With its closing zero, for Windows.
pub fn terminated(text: &[u16]) -> Vec<u16> {
    text.iter().copied().take_while(|c| *c != 0).chain([0]).collect()
}

pub fn wide(text: &str) -> Vec<u16> {
    text.encode_utf16().chain([0]).collect()
}

/// The text before the zero in a buffer Windows filled.
pub fn filled(buffer: &[u16]) -> String {
    String::from_utf16_lossy(&buffer[..buffer.iter().position(|c| *c == 0).unwrap_or(buffer.len())])
}

/// The interface language: 0 Korean, 1 English, 2 Japanese, 3 Chinese (loc::Which).
pub fn say<'a>(lang: i32, words: [&'a str; 4]) -> &'a str {
    words[if (1..4).contains(&lang) { lang as usize } else { 0 }]
}
