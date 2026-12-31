//! Zero-allocation JSONL telemetry scanners for AI Usage widget (Codex & Claude).
//! Runs periodically in the background; avoiding std::string allocations and strtod
//! reduces wake-up CPU time and battery draw while keeping exact numerical parity.

#[repr(C)]
pub struct OtbCodexScan {
    pub exact_5h: i32,
    pub reset_5h: i64,
    pub exact_7d: i32,
    pub reset_7d: i64,
    pub total_tokens: i64,
}

#[repr(C)]
pub struct OtbClaudeScan {
    pub tokens: i64,
    pub turns: i32,
}

#[inline]
fn find_bytes(haystack: &[u8], needle: &[u8], from: usize) -> Option<usize> {
    if needle.is_empty() || from + needle.len() > haystack.len() {
        return None;
    }
    let first = needle[0];
    let limit = haystack.len() - needle.len();
    let mut i = from;
    while i <= limit {
        if unsafe { *haystack.get_unchecked(i) } == first {
            if &haystack[i..i + needle.len()] == needle {
                return Some(i);
            }
        }
        i += 1;
    }
    None
}

#[inline]
fn rfind_bytes(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || needle.len() > haystack.len() {
        return None;
    }
    let first = needle[0];
    let mut i = haystack.len() - needle.len();
    loop {
        if unsafe { *haystack.get_unchecked(i) } == first {
            if &haystack[i..i + needle.len()] == needle {
                return Some(i);
            }
        }
        if i == 0 {
            return None;
        }
        i -= 1;
    }
}

#[inline]
fn find_json_int_after(data: &[u8], from: usize, key_quoted: &[u8], max_span: usize) -> i64 {
    let end = from.saturating_add(max_span).saturating_add(key_quoted.len()).min(data.len());
    let slice = &data[..end];
    let pos = match find_bytes(slice, key_quoted, from) {
        Some(p) if p - from <= max_span => p + key_quoted.len(),
        _ => return -1,
    };
    let colon_limit = from.saturating_add(max_span).saturating_add(key_quoted.len()).saturating_add(16).min(data.len());
    let mut p = pos;
    while p < colon_limit && unsafe { *data.get_unchecked(p) } != b':' {
        p += 1;
    }
    if p >= colon_limit {
        return -1;
    }
    p += 1;
    while p < data.len() {
        let b = unsafe { *data.get_unchecked(p) };
        if b == b' ' || b == b'\t' {
            p += 1;
        } else {
            break;
        }
    }
    if p >= data.len() {
        return -1;
    }
    let mut neg = false;
    if unsafe { *data.get_unchecked(p) } == b'-' {
        neg = true;
        p += 1;
    }
    if p >= data.len() || !unsafe { *data.get_unchecked(p) }.is_ascii_digit() {
        return -1;
    }
    let mut val: i64 = 0;
    while p < data.len() {
        let b = unsafe { *data.get_unchecked(p) };
        if b.is_ascii_digit() {
            val = val.saturating_mul(10).saturating_add((b - b'0') as i64);
            p += 1;
        } else {
            break;
        }
    }
    // Round half away from zero if a fractional part is present (matches std::llround(strtod)).
    if p < data.len() && unsafe { *data.get_unchecked(p) } == b'.' {
        p += 1;
        if p < data.len() {
            let d = unsafe { *data.get_unchecked(p) };
            if d.is_ascii_digit() && d >= b'5' {
                val = val.saturating_add(1);
            }
        }
    }
    if neg { -val } else { val }
}

#[no_mangle]
pub unsafe extern "C" fn otb_ai_scan_codex_tail(
    data: *const u8,
    len: usize,
    want_5h: i32,
    want_7d: i32,
    out: *mut OtbCodexScan,
) {
    if out.is_null() {
        return;
    }
    let res = &mut *out;
    res.exact_5h = -1;
    res.reset_5h = 0;
    res.exact_7d = -1;
    res.reset_7d = 0;
    res.total_tokens = 0;
    if data.is_null() || len == 0 {
        return;
    }
    let bytes = core::slice::from_raw_parts(data, len);

    if want_5h != 0 || want_7d != 0 {
        if let Some(rl) = rfind_bytes(bytes, b"\"rate_limits\"") {
            if want_5h != 0 {
                if let Some(pri) = find_bytes(bytes, b"\"primary\"", rl) {
                    if pri - rl < 200 {
                        let pct = find_json_int_after(bytes, pri, b"\"used_percent\"", 220);
                        if (0..=100).contains(&pct) {
                            res.exact_5h = pct as i32;
                            res.reset_5h = find_json_int_after(bytes, pri, b"\"resets_at\"", 280);
                        }
                    }
                } else {
                    let pct = find_json_int_after(bytes, rl, b"\"used_percent\"", 260);
                    if (0..=100).contains(&pct) {
                        res.exact_5h = pct as i32;
                        res.reset_5h = find_json_int_after(bytes, rl, b"\"resets_at\"", 320);
                    }
                }
            }
            if want_7d != 0 {
                if let Some(sec) = find_bytes(bytes, b"\"secondary\"", rl) {
                    if sec - rl < 450 {
                        let pct = find_json_int_after(bytes, sec, b"\"used_percent\"", 220);
                        if (0..=100).contains(&pct) {
                            res.exact_7d = pct as i32;
                            res.reset_7d = find_json_int_after(bytes, sec, b"\"resets_at\"", 280);
                        }
                    }
                }
            }
        }
    }

    if let Some(tc) = rfind_bytes(bytes, b"\"total_token_usage\"") {
        let tot = find_json_int_after(bytes, tc, b"\"total_tokens\"", 260);
        if tot > 0 {
            res.total_tokens = tot;
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn otb_ai_scan_claude_chunk(
    data: *const u8,
    len: usize,
    out: *mut OtbClaudeScan,
) {
    if out.is_null() {
        return;
    }
    let res = &mut *out;
    res.tokens = 0;
    res.turns = 0;
    if data.is_null() || len == 0 {
        return;
    }
    let bytes = core::slice::from_raw_parts(data, len);
    let mut pos = 0usize;
    let mut tokens: i64 = 0;
    let mut turns: i32 = 0;
    while let Some(found) = find_bytes(bytes, b"\"usage\":", pos) {
        let in_tok = find_json_int_after(bytes, found, b"\"input_tokens\"", 160);
        let out_tok = find_json_int_after(bytes, found, b"\"output_tokens\"", 200);
        if in_tok > 0 || out_tok > 0 {
            tokens = tokens.saturating_add(in_tok.max(0)).saturating_add(out_tok.max(0));
            turns = turns.saturating_add(1);
        }
        pos = found + 8;
    }
    res.tokens = tokens;
    res.turns = turns;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_int_after_long_key_near_span_limit() {
        let mut data = vec![b' '; 10];
        data.extend_from_slice(br#""total_tokens" : 42"#);
        assert_eq!(find_json_int_after(&data, 0, b"\"total_tokens\"", 10), 42);
        assert_eq!(find_json_int_after(&data, 0, b"\"total_tokens\"", usize::MAX), 42);
    }
}
