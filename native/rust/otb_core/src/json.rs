use core::ptr;
use core::slice;

// ============================================================================
// Fast RFC-8259 JSON String Unescaper & Escaper (Zero Heap Allocations)
// ============================================================================

#[inline]
fn hex_val(b: u8) -> i32 {
    match b {
        b'0'..=b'9' => (b - b'0') as i32,
        b'a'..=b'f' => (b - b'a' + 10) as i32,
        b'A'..=b'F' => (b - b'A' + 10) as i32,
        _ => -1,
    }
}

#[inline]
fn parse_hex4(bytes: &[u8]) -> u32 {
    // Matches std::strtoul(s.substr(i, 4).c_str(), nullptr, 16) even on partial hex prefixes.
    let mut val = 0u32;
    for &b in &bytes[..4] {
        let d = hex_val(b);
        if d < 0 {
            break;
        }
        val = (val << 4) | (d as u32);
    }
    val
}

#[inline]
fn push_utf8(out: &mut [u8], written: &mut usize, code: u32) -> bool {
    let w = *written;
    if code < 0x80 {
        if w + 1 > out.len() {
            return false;
        }
        out[w] = code as u8;
        *written = w + 1;
    } else if code < 0x800 {
        if w + 2 > out.len() {
            return false;
        }
        out[w] = (0xC0 | (code >> 6)) as u8;
        out[w + 1] = (0x80 | (code & 0x3F)) as u8;
        *written = w + 2;
    } else if code < 0x10000 {
        if w + 3 > out.len() {
            return false;
        }
        out[w] = (0xE0 | (code >> 12)) as u8;
        out[w + 1] = (0x80 | ((code >> 6) & 0x3F)) as u8;
        out[w + 2] = (0x80 | (code & 0x3F)) as u8;
        *written = w + 3;
    } else {
        if w + 4 > out.len() {
            return false;
        }
        out[w] = (0xF0 | (code >> 18)) as u8;
        out[w + 1] = (0x80 | ((code >> 12) & 0x3F)) as u8;
        out[w + 2] = (0x80 | ((code >> 6) & 0x3F)) as u8;
        out[w + 3] = (0x80 | (code & 0x3F)) as u8;
        *written = w + 4;
    }
    true
}

/// Parses a JSON string literal starting at `start` (which must point at `"`).
/// Returns:
///   1 on success (`*out_len` bytes written to `out`, `*next_pos` set right after closing `"`)
///   0 on malformed JSON string
///  -1 if `out_cap` is too small (caller should grow buffer and retry)
#[no_mangle]
pub unsafe extern "C" fn otb_json_unescape_string(
    src: *const u8,
    len: usize,
    start: usize,
    out: *mut u8,
    out_cap: usize,
    out_len: *mut usize,
    next_pos: *mut usize,
) -> i32 {
    if src.is_null() || out.is_null() || out_len.is_null() || next_pos.is_null() || start >= len {
        return 0;
    }
    let s = slice::from_raw_parts(src, len);
    if s[start] != b'"' {
        return 0;
    }
    let dst = slice::from_raw_parts_mut(out, out_cap);
    let mut i = start + 1;
    let mut w = 0usize;

    while i < len {
        // Fast scan for next '"' or '\\' to copy clean spans in bulk.
        let chunk_start = i;
        while i < len {
            let b = *s.get_unchecked(i);
            if b == b'"' || b == b'\\' {
                break;
            }
            i += 1;
        }
        let span = i - chunk_start;
        if span > 0 {
            if w + span > out_cap {
                return -1;
            }
            ptr::copy_nonoverlapping(src.add(chunk_start), out.add(w), span);
            w += span;
        }
        if i >= len {
            return 0;
        }
        let b = *s.get_unchecked(i);
        i += 1;
        if b == b'"' {
            *out_len = w;
            *next_pos = i;
            return 1;
        }
        // Escape sequence
        if i >= len {
            return 0;
        }
        let e = *s.get_unchecked(i);
        i += 1;
        match e {
            b'n' => {
                if w >= out_cap { return -1; }
                dst[w] = b'\n';
                w += 1;
            }
            b't' => {
                if w >= out_cap { return -1; }
                dst[w] = b'\t';
                w += 1;
            }
            b'r' => {
                if w >= out_cap { return -1; }
                dst[w] = b'\r';
                w += 1;
            }
            b'b' => {
                if w >= out_cap { return -1; }
                dst[w] = 0x08;
                w += 1;
            }
            b'f' => {
                if w >= out_cap { return -1; }
                dst[w] = 0x0C;
                w += 1;
            }
            b'u' => {
                if i + 4 > len {
                    return 0;
                }
                let mut code = parse_hex4(&s[i..i + 4]);
                i += 4;
                if (0xD800..0xDC00).contains(&code)
                    && i + 6 <= len
                    && s[i] == b'\\'
                    && s[i + 1] == b'u'
                {
                    let low = parse_hex4(&s[i + 2..i + 6]);
                    if (0xDC00..0xE000).contains(&low) {
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                        i += 6;
                    }
                }
                if !push_utf8(dst, &mut w, code) {
                    return -1;
                }
            }
            _ => {
                if w >= out_cap { return -1; }
                dst[w] = e;
                w += 1;
            }
        }
    }
    0
}

const HEX_LOWER: [u8; 16] = *b"0123456789abcdef";

/// Escapes `src[..len]` as a quoted JSON UTF-8 string into `out[..out_cap]`.
/// Worst-case output size is `len * 6 + 2`. Returns bytes written, or `usize::MAX` if `out_cap` is insufficient.
#[no_mangle]
pub unsafe extern "C" fn otb_json_escape_utf8(
    src: *const u8,
    len: usize,
    out: *mut u8,
    out_cap: usize,
) -> usize {
    if out.is_null() || out_cap < 2 {
        return usize::MAX;
    }
    let dst = slice::from_raw_parts_mut(out, out_cap);
    dst[0] = b'"';
    let mut w = 1usize;

    if !src.is_null() && len > 0 {
        let s = slice::from_raw_parts(src, len);
        let mut i = 0usize;
        while i < len {
            let chunk_start = i;
            while i < len {
                let c = *s.get_unchecked(i);
                if c < 0x20 || c == b'"' || c == b'\\' {
                    break;
                }
                i += 1;
            }
            let span = i - chunk_start;
            if span > 0 {
                if w + span + 1 > out_cap {
                    return usize::MAX;
                }
                ptr::copy_nonoverlapping(src.add(chunk_start), out.add(w), span);
                w += span;
            }
            if i >= len {
                break;
            }
            let c = *s.get_unchecked(i);
            i += 1;
            match c {
                b'"' => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'"';
                    w += 2;
                }
                b'\\' => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'\\';
                    w += 2;
                }
                b'\n' => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'n';
                    w += 2;
                }
                b'\r' => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'r';
                    w += 2;
                }
                b'\t' => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b't';
                    w += 2;
                }
                0x08 => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'b';
                    w += 2;
                }
                0x0C => {
                    if w + 3 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'f';
                    w += 2;
                }
                _ => {
                    if w + 7 > out_cap { return usize::MAX; }
                    dst[w] = b'\\';
                    dst[w + 1] = b'u';
                    dst[w + 2] = b'0';
                    dst[w + 3] = b'0';
                    dst[w + 4] = HEX_LOWER[(c >> 4) as usize];
                    dst[w + 5] = HEX_LOWER[(c & 0x0F) as usize];
                    w += 6;
                }
            }
        }
    }
    if w >= out_cap {
        return usize::MAX;
    }
    dst[w] = b'"';
    w + 1
}
