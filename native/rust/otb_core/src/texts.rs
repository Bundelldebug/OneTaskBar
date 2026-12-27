//! "글자 수 …", "base64 …", "url 인코딩 …", "sha256 …", "대문자 …": something made of the text that was typed.

use crate::ffi::say;
use windows::Win32::Security::Cryptography::{
    BCryptHash, CryptBinaryToStringW, CryptStringToBinaryW, BCRYPT_ALG_HANDLE, BCRYPT_MD5_ALG_HANDLE, BCRYPT_SHA1_ALG_HANDLE, BCRYPT_SHA256_ALG_HANDLE,
    CRYPT_STRING_BASE64, CRYPT_STRING_NOCRLF,
};

fn base64(text: &str) -> Option<String> {
    let mut room = 0;
    let flags = windows::Win32::Security::Cryptography::CRYPT_STRING(CRYPT_STRING_BASE64.0 | CRYPT_STRING_NOCRLF);
    unsafe {
        CryptBinaryToStringW(text.as_bytes(), flags, None, &mut room).ok().ok()?;
        let mut made = vec![0u16; room as usize];
        CryptBinaryToStringW(text.as_bytes(), flags, Some(windows::core::PWSTR(made.as_mut_ptr())), &mut room).ok().ok()?;
        Some(String::from_utf16_lossy(&made[..room as usize]))
    }
}

/// Only what is text again afterwards.
fn from_base64(text: &str) -> Option<String> {
    // The kind used in addresses, and without its padding.
    let mut kept: String = text.chars().filter(|c| !c.is_whitespace()).map(|c| if c == '-' { '+' } else if c == '_' { '/' } else { c }).collect();
    while kept.len() % 4 != 0 {
        kept.push('=');
    }
    let wide: Vec<u16> = kept.encode_utf16().collect();
    let mut room = wide.len() as u32;
    let mut made = vec![0u8; room as usize];
    unsafe { CryptStringToBinaryW(&wide, CRYPT_STRING_BASE64, Some(made.as_mut_ptr()), &mut room, None, None) }.ok()?;
    made.truncate(room as usize);
    printed(made)
}

fn printed(bytes: Vec<u8>) -> Option<String> {
    String::from_utf8(bytes).ok().filter(|text| !text.is_empty() && !text.contains('\0'))
}

fn to_url(text: &str) -> String {
    text.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect()
}

fn from_url(text: &str) -> Option<String> {
    let bytes = text.as_bytes();
    let mut made = Vec::with_capacity(bytes.len());
    let mut at = 0;
    while at < bytes.len() {
        if bytes[at] == b'%' {
            let pair = core::str::from_utf8(bytes.get(at + 1..at + 3)?).ok().filter(|pair| pair.bytes().all(|b| b.is_ascii_hexdigit()))?;
            made.push(u8::from_str_radix(pair, 16).ok()?);
            at += 3;
        } else {
            made.push(if bytes[at] == b'+' { b' ' } else { bytes[at] });
            at += 1;
        }
    }
    printed(made)
}

fn hash(kind: BCRYPT_ALG_HANDLE, size: usize, text: &str) -> Option<String> {
    let mut made = vec![0u8; size];
    unsafe { BCryptHash(kind, None, text.as_bytes(), &mut made) }.ok().ok()?;
    Some(made.iter().map(|b| format!("{b:02x}")).collect())
}

fn count(text: &str, lang: i32) -> String {
    let all = text.chars().count();
    let solid = text.chars().filter(|c| !c.is_whitespace()).count();
    let words = text.split_whitespace().count();
    say(lang, ["{a}자 · 공백 빼고 {s}자 · 낱말 {w}개 · {b}바이트", "{a} characters · {s} without spaces · {w} words · {b} bytes", "{a}文字 · 空白を除いて{s}文字 · {w}語 · {b}バイト", "{a}个字符 · 不含空格 {s} · {w} 个词 · {b} 字节"])
        .replace("{a}", &all.to_string())
        .replace("{s}", &solid.to_string())
        .replace("{w}", &words.to_string())
        .replace("{b}", &text.len().to_string())
}

/// `typed` as it was typed, in one line. None when the words ask for nothing here.
pub fn make(typed: &str, lang: i32) -> Option<String> {
    let typed = typed.trim();
    // The word in any letters; the text after it as it is.
    let after = |words: &str| {
        words.split('|').find_map(|word| {
            let head = typed.get(..word.len())?;
            let rest = typed[word.len()..].strip_prefix(' ')?.trim();
            (head.eq_ignore_ascii_case(word) && !rest.is_empty()).then_some(rest)
        })
    };
    if let Some(text) = after("글자 수|글자수|count characters|character count|文字数|字数") {
        return Some(count(text, lang));
    }
    if let Some(text) = after("base64 풀기|base64 디코딩|base64 해독|base64 decode|decode base64|base64 デコード|base64 解码") {
        return from_base64(text);
    }
    if let Some(text) = after("base64 만들기|base64 인코딩|base64 encode|encode base64|base64") {
        return base64(text);
    }
    if let Some(text) = after("url 풀기|url 디코딩|url decode|decode url|url デコード|url 解码") {
        return from_url(text);
    }
    if let Some(text) = after("url 만들기|url 인코딩|url encode|encode url|url エンコード|url 编码") {
        return Some(to_url(text));
    }
    if let Some(text) = after("sha256|sha-256") {
        return hash(BCRYPT_SHA256_ALG_HANDLE, 32, text);
    }
    if let Some(text) = after("sha1|sha-1") {
        return hash(BCRYPT_SHA1_ALG_HANDLE, 20, text);
    }
    if let Some(text) = after("md5") {
        return hash(BCRYPT_MD5_ALG_HANDLE, 16, text);
    }
    if let Some(text) = after("대문자|uppercase|upper case|大文字|大写") {
        return Some(text.to_uppercase()).filter(|made| made != text);
    }
    let text = after("소문자|lowercase|lower case|小文字|小写")?;
    Some(text.to_lowercase()).filter(|made| made != text)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn made_of_the_text() {
        for (typed, wanted) in [
            ("글자 수 안녕 One", "6자 · 공백 빼고 5자 · 낱말 2개 · 10바이트"),
            ("base64 Hello", "SGVsbG8="),
            ("Base64 풀기 SGVsbG8", "Hello"),
            ("base64 decode 7ZWc6riA", "한글"),
            ("url 인코딩 한 글", "%ED%95%9C%20%EA%B8%80"),
            ("URL 풀기 %ED%95%9C+a", "한 a"),
            ("md5 abc", "900150983cd24fb0d6963f7d28e17f72"),
            ("sha1 abc", "a9993e364706816aba3e25717850c26c9cd0d89d"),
            ("sha256 abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
            ("대문자 One ui", "ONE UI"),
            ("소문자 One UI", "one ui"),
        ] {
            assert_eq!(make(typed, 0).as_deref(), Some(wanted), "{typed}");
        }
    }

    #[test]
    fn left_alone() {
        for typed in ["글자 수", "base64", "base64 풀기 !!!", "base64 풀기 /////w==", "url 풀기 %zz", "sha256sum", "대문자", "대문자 한글", "글자 수집", "한", "é"] {
            assert_eq!(make(typed, 0), None, "{typed}");
        }
    }
}
