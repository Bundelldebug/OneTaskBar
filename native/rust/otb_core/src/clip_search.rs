//! Clipboard search qualifiers apply only at the start of a query.
use crate::clip::{link, otb_find_text};
use crate::ffi::slice;

fn matches(text: &[u16], image: bool, pinned: bool, mut query: &[u16]) -> bool {
    while query.first() == Some(&58) {
        if query.get(1) == Some(&58) {
            query = &query[1..];
            break;
        }
        let end = query.iter().position(|&c| c <= 32).unwrap_or(query.len());
        let key = &query[1..end];
        let is = |name: &str| key.iter().copied().eq(name.encode_utf16());
        let accept = if is("pin") || is("고정") {
            pinned
        } else if is("image") || is("이미지") {
            image
        } else if is("text") || is("텍스트") {
            !image
        } else if is("link") || is("링크") {
            !image && link(&String::from_utf16_lossy(text)).is_some()
        } else if is("color") || is("색상") {
            !image
                && text.len() <= 40
                && crate::answers::hex_colour(String::from_utf16_lossy(text).trim()).is_some()
        } else if is("lines") || is("여러줄") {
            !image && text.contains(&10)
        } else {
            break;
        };
        if !accept {
            return false;
        }
        query = &query[end..];
        while query.first().is_some_and(|c| *c <= 32) {
            query = &query[1..];
        }
    }
    query.is_empty()
        || unsafe {
            otb_find_text(
                text.as_ptr(),
                text.len(),
                query.as_ptr(),
                query.len(),
                std::ptr::null_mut(),
            ) >= 0
        }
}

/// # Safety
/// Both strings contain the indicated numbers of UTF-16 units.
#[no_mangle]
pub unsafe extern "C" fn otb_clip_matches(
    text: *const u16,
    len: usize,
    image: bool,
    pinned: bool,
    query: *const u16,
    count: usize,
) -> bool {
    matches(slice(text, len), image, pinned, slice(query, count))
}

#[test]
fn combined_filters_and_literal_colons() {
    let check = |s: &str, image, pinned, q: &str| {
        matches(
            &s.encode_utf16().collect::<Vec<_>>(),
            image,
            pinned,
            &q.encode_utf16().collect::<Vec<_>>(),
        )
    };
    assert!(check("360 × 180", true, true, ":고정  :image 360"));
    assert!(!check("360 × 180", true, false, ":pin :이미지"));
    assert!(!check("360 × 180", true, true, ":text"));
    assert!(check("https://example.com", false, false, ":링크 EXAMPLE"));
    assert!(!check("see https://example.com", false, true, ":link"));
    assert!(check("#abcd12", false, false, ":color"));
    assert!(!check("#zzzzzz", false, false, ":색상"));
    assert!(check("one\r\ntwo", false, false, ":텍스트 :여러줄 two"));
    assert!(check("x :image", false, false, "::image"));
    assert!(check("x :other", false, false, ":other"));
    assert!(check("x", false, false, ""));
}
