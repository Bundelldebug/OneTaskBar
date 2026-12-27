use core::slice;

const CHO: [u16; 19] = [
    0x3131, 0x3132, 0x3134, 0x3137, 0x3138, 0x3139, 0x3141, 0x3142, 0x3143, 0x3145,
    0x3146, 0x3147, 0x3148, 0x3149, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E,
];
const JUNG: [u16; 21] = [
    0x314F, 0x3150, 0x3151, 0x3152, 0x3153, 0x3154, 0x3155, 0x3156, 0x3157, 0x3158,
    0x3159, 0x315A, 0x315B, 0x315C, 0x315D, 0x315E, 0x315F, 0x3160, 0x3161, 0x3162,
    0x3163,
];
const JONG: [u16; 28] = [
    0x0020, 0x3131, 0x3132, 0x3133, 0x3134, 0x3135, 0x3136, 0x3137, 0x3139, 0x313A,
    0x313B, 0x313C, 0x313D, 0x313E, 0x313F, 0x3140, 0x3141, 0x3142, 0x3144, 0x3145,
    0x3146, 0x3147, 0x3148, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E,
];

const LETTERS: [u8; 26] = *b"qwertyuiopasdfghjklzxcvbnm";
const PLAIN: [u16; 26] = [
    0x3142, 0x3148, 0x3137, 0x3131, 0x3145, 0x315B, 0x3155, 0x3151, 0x3150, 0x3154,
    0x3141, 0x3134, 0x3147, 0x3139, 0x314E, 0x3157, 0x3153, 0x314F, 0x3163, 0x314B,
    0x314C, 0x314A, 0x314D, 0x3160, 0x315C, 0x3161,
];
const SHIFT_LETTERS: [u8; 7] = *b"qwertop";
const SHIFT_JAMO: [u16; 7] = [0x3143, 0x3149, 0x3138, 0x3132, 0x3146, 0x3152, 0x3156];

const VOWEL_PAIRS: [(u16, u16, u16); 7] = [
    (0x3157, 0x314F, 0x3158), // ㅗㅏㅘ
    (0x3157, 0x3150, 0x3159), // ㅗㅐㅙ
    (0x3157, 0x3163, 0x315A), // ㅗㅣㅚ
    (0x315C, 0x3153, 0x315D), // ㅜㅓㅝ
    (0x315C, 0x3154, 0x315E), // ㅜㅔㅞ
    (0x315C, 0x3163, 0x315F), // ㅜㅣㅟ
    (0x3161, 0x3163, 0x3162), // ㅡㅣㅢ
];

const END_PAIRS: [(u16, u16, u16); 11] = [
    (0x3131, 0x3145, 0x3133), // ㄱㅅㄳ
    (0x3134, 0x3148, 0x3135), // ㄴㅈㄵ
    (0x3134, 0x314E, 0x3136), // ㄴㅎㄶ
    (0x3139, 0x3131, 0x313A), // ㄹㄱㄺ
    (0x3139, 0x3141, 0x313B), // ㄹㅁㄻ
    (0x3139, 0x3142, 0x313C), // ㄹㅂㄼ
    (0x3139, 0x3145, 0x313D), // ㄹㅅㄽ
    (0x3139, 0x314C, 0x313E), // ㄹㅌㄾ
    (0x3139, 0x314D, 0x313F), // ㄹㅍㄿ
    (0x3139, 0x314E, 0x3140), // ㄹㅎㅀ
    (0x3142, 0x3145, 0x3144), // ㅂㅅㅄ
];

// Pre-normalized word patterns (matching Words(entry[0])) paired with Korean alias strings.
const ALIASES: &[(&str, &str)] = &[
    ("chatgpt", "챗지피티 챗GPT 챗쥐피티 지피티"),
    ("codex", "코덱스"),
    ("claude", "클로드"),
    ("chrome", "크롬 구글크롬"),
    ("edge", "엣지 마이크로소프트엣지"),
    ("firefox", "파이어폭스 파폭"),
    ("whale", "웨일 네이버웨일"),
    ("opera", "오페라"),
    ("brave", "브레이브"),
    ("samsung internet", "삼성인터넷 삼성브라우저"),
    ("steam", "스팀"),
    ("epicgames", "에픽게임즈 에픽"),
    ("discord", "디스코드 디코"),
    ("spotify", "스포티파이 스포티"),
    ("telegram", "텔레그램 텔레"),
    ("slack", "슬랙"),
    ("zoom", "줌"),
    ("teams", "팀즈 팀스"),
    ("line", "라인"),
    ("kakaotalk", "카카오톡 카톡"),
    ("notion", "노션"),
    ("obsidian", "옵시디언"),
    ("figma", "피그마"),
    ("obs", "오비에스 방송"),
    ("vlc", "브이엘씨"),
    ("potplayer", "팟플레이어"),
    ("youtube", "유튜브"),
    ("netflix", "넷플릭스"),
    ("github", "깃허브 깃헙"),
    ("visual studio code", "비주얼스튜디오코드 브이에스코드 비쥬얼스튜디오"),
    ("visual studio", "비주얼스튜디오 비쥬얼스튜디오"),
    ("vscode", "브이에스코드 비주얼스튜디오코드"),
    ("powershell", "파워쉘 파워셸 파워쉘"),
    ("terminal", "터미널 명령 프롬프트"),
    ("word", "워드"),
    ("excel", "엑셀"),
    ("powerpoint", "파워포인트 피피티"),
    ("onenote", "원노트"),
    ("outlook", "아웃룩"),
    ("photoshop", "포토샵 포샵"),
    ("illustrator", "일러스트레이터 일러스트"),
    ("premiere", "프리미어"),
    ("lightroom", "라이트룸"),
    ("minecraft", "마인크래프트 마크"),
    ("league of legends", "리그오브레전드 롤"),
    ("riot", "라이엇"),
    ("battle net", "배틀넷"),
    ("valorant", "발로란트 발로"),
    ("overwatch", "오버워치"),
    ("paint", "그림판"),
    ("notepad", "메모장"),
    ("calculator", "계산기"),
    ("explorer", "탐색기 파일"),
    ("settings", "설정"),
    ("store", "스토어 마이크로소프트스토어"),
    ("whatsapp", "왓츠앱 왓츠앱"),
    ("instagram", "인스타그램 인스타"),
    ("twitter", "트위터"),
    ("facebook", "페이스북"),
    ("tiktok", "틱톡"),
    ("twitch", "트위치"),
    ("dropbox", "드롭박스"),
    ("onedrive", "원드라이브"),
    ("google drive", "구글드라이브"),
    ("adobe", "어도비"),
    ("autocad", "오토캐드"),
    ("blender", "블렌더"),
    ("unity", "유니티"),
    ("docker", "도커"),
    ("python", "파이썬"),
    ("java", "자바"),
    ("zip", "압축 알집"),
    ("winrar", "윈라르 압축"),
    ("7 zip", "세븐집 압축"),
    ("bandizip", "반디집 압축"),
    ("everything", "에브리씽"),
];

#[inline]
fn idx_u16(table: &[u16], c: u16) -> isize {
    for (i, &v) in table.iter().enumerate() {
        if v == c {
            return i as isize;
        }
    }
    -1
}

#[inline]
fn key_jamo(letter: u16) -> u16 {
    if letter >= 128 {
        return 0;
    }
    let b = letter as u8;
    let lower = b.to_ascii_lowercase();
    let idx = match LETTERS.iter().position(|&x| x == lower) {
        Some(i) => i,
        None => return 0,
    };
    if b != lower {
        if let Some(si) = SHIFT_LETTERS.iter().position(|&x| x == lower) {
            return SHIFT_JAMO[si];
        }
    }
    PLAIN[idx]
}

struct Composer {
    out: Vec<u16>,
    cho: isize,
    jung: isize,
    jong: isize,
}

impl Composer {
    fn new(cap: usize) -> Self {
        Self {
            out: Vec::with_capacity(cap),
            cho: -1,
            jung: -1,
            jong: 0,
        }
    }

    #[inline]
    fn flush(&mut self) {
        if self.cho >= 0 && self.jung >= 0 {
            let code = 0xAC00 + ((self.cho * 21 + self.jung) * 28 + self.jong) as u16;
            self.out.push(code);
        } else if self.cho >= 0 {
            self.out.push(CHO[self.cho as usize]);
        } else if self.jung >= 0 {
            self.out.push(JUNG[self.jung as usize]);
        }
        self.cho = -1;
        self.jung = -1;
        self.jong = 0;
    }

    #[inline]
    fn other(&mut self, value: u16) {
        self.flush();
        self.out.push(value);
    }

    #[inline]
    fn add_vowel(&mut self, vowel: isize) {
        if self.cho >= 0 && self.jung < 0 {
            self.jung = vowel;
            return;
        }
        if self.cho >= 0 && self.jung >= 0 && self.jong == 0 {
            let cur = JUNG[self.jung as usize];
            let nxt = JUNG[vowel as usize];
            for &(a, b, c) in &VOWEL_PAIRS {
                if a == cur && b == nxt {
                    self.jung = idx_u16(&JUNG, c);
                    return;
                }
            }
        }
        if self.cho >= 0 && self.jung >= 0 && self.jong > 0 {
            let last = JONG[self.jong as usize];
            let mut split = None;
            for &(a, b, c) in &END_PAIRS {
                if c == last {
                    split = Some((a, b));
                    break;
                }
            }
            let carried = if let Some((a, b)) = split {
                self.jong = idx_u16(&JONG, a);
                idx_u16(&CHO, b)
            } else {
                self.jong = 0;
                idx_u16(&CHO, last)
            };
            self.flush();
            self.cho = carried;
            self.jung = vowel;
            return;
        }
        self.flush();
        self.jung = vowel;
    }

    #[inline]
    fn add(&mut self, jamo: u16) {
        let vowel = idx_u16(&JUNG, jamo);
        if vowel >= 0 {
            self.add_vowel(vowel);
            return;
        }
        let start = idx_u16(&CHO, jamo);
        if self.cho < 0 || self.jung < 0 {
            self.flush();
            self.cho = start;
            return;
        }
        if self.jong == 0 {
            let end = idx_u16(&JONG, jamo);
            if end > 0 {
                self.jong = end;
                return;
            }
            self.flush();
            self.cho = start;
            return;
        }
        let cur = JONG[self.jong as usize];
        for &(a, b, c) in &END_PAIRS {
            if a == cur && b == jamo {
                self.jong = idx_u16(&JONG, c);
                return;
            }
        }
        self.flush();
        self.cho = start;
    }

    fn finish(mut self) -> Vec<u16> {
        self.flush();
        self.out
    }
}

pub fn from_english_vec(input: &[u16]) -> Vec<u16> {
    let mut c = Composer::new(input.len());
    for &ch in input {
        let j = key_jamo(ch);
        if j == 0 {
            c.other(ch);
        } else {
            c.add(j);
        }
    }
    c.finish()
}

fn spell_jamo(out: &mut Vec<u16>, jamo: u16) {
    for &(a, b, c) in &VOWEL_PAIRS {
        if c == jamo {
            spell_jamo(out, a);
            spell_jamo(out, b);
            return;
        }
    }
    for &(a, b, c) in &END_PAIRS {
        if c == jamo {
            spell_jamo(out, a);
            spell_jamo(out, b);
            return;
        }
    }
    let si = idx_u16(&SHIFT_JAMO, jamo);
    if si >= 0 {
        out.push(SHIFT_LETTERS[si as usize].to_ascii_uppercase() as u16);
        return;
    }
    let pi = idx_u16(&PLAIN, jamo);
    if pi >= 0 {
        out.push(LETTERS[pi as usize] as u16);
    }
}

pub fn to_english_vec(input: &[u16]) -> Vec<u16> {
    let mut out = Vec::with_capacity(input.len() * 2);
    for &v in input {
        if (0xAC00..=0xD7A3).contains(&v) {
            let idx = (v - 0xAC00) as usize;
            spell_jamo(&mut out, CHO[idx / 588]);
            spell_jamo(&mut out, JUNG[(idx % 588) / 28]);
            let end = idx % 28;
            if end > 0 {
                spell_jamo(&mut out, JONG[end]);
            }
        } else if (0x3131..=0x3163).contains(&v) {
            spell_jamo(&mut out, v);
        } else {
            out.push(v);
        }
    }
    out
}

#[inline]
fn fold_char(c: u16) -> Option<u16> {
    // Fast path for ASCII
    if c < 128 {
        let b = c as u8;
        if b.is_ascii_whitespace() {
            return None;
        }
        return Some(b.to_ascii_lowercase() as u16);
    }
    // Hangul syllables: already NFKC-normalized
    if (0xAC00..=0xD7A3).contains(&c) {
        return Some(c);
    }
    // Hangul compatibility jamo (0x3131..=0x3163) -> NFKC maps to conjoining jamo!
    // Wait: Win32 NormalizationKC maps 0x3131..0x314E (ㄱ..ㅎ) to Hangul Choseong 0x1100..0x1112,
    // and 0x314F..0x3163 (ㅏ..ㅣ) to Hangul Jungseong 0x1161..0x1175!
    // Matching Win32 NormalizationKC EXACTLY is critical so chosung queries like "ㅋㄹ" match Initials()!
    if (0x3131..=0x3163).contains(&c) {
        let ch = match c {
            0x3131 => 0x1100, // ㄱ
            0x3132 => 0x1101, // ㄲ
            0x3133 => 0x11AA, // ㄳ
            0x3134 => 0x1102, // ㄴ
            0x3135 => 0x11AC, // ㄵ
            0x3136 => 0x11AD, // ㄶ
            0x3137 => 0x1103, // ㄷ
            0x3138 => 0x1104, // ㄸ
            0x3139 => 0x1105, // ㄹ
            0x313A => 0x11B0, // ㄺ
            0x313B => 0x11B1, // ㄻ
            0x313C => 0x11B2, // ㄼ
            0x313D => 0x11B3, // ㄽ
            0x313E => 0x11B4, // ㄾ
            0x313F => 0x11B5, // ㄿ
            0x3140 => 0x11B6, // ㅀ
            0x3141 => 0x1106, // ㅁ
            0x3142 => 0x1107, // ㅂ
            0x3143 => 0x1108, // ㅃ
            0x3144 => 0x11B9, // ㅄ
            0x3145 => 0x1109, // ㅅ
            0x3146 => 0x110A, // ㅆ
            0x3147 => 0x110B, // ㅇ
            0x3148 => 0x110C, // ㅈ
            0x3149 => 0x110D, // ㅉ
            0x314A => 0x110E, // ㅊ
            0x314B => 0x110F, // ㅋ
            0x314C => 0x1110, // ㅌ
            0x314D => 0x1111, // ㅍ
            0x314E => 0x1112, // ㅎ
            0x314F..=0x3163 => 0x1161 + (c - 0x314F), // ㅏ..ㅣ
            _ => c,
        };
        return Some(ch);
    }
    // Fullwidth ASCII (0xFF01..=0xFF5E) -> ASCII lowercase
    if (0xFF01..=0xFF5E).contains(&c) {
        let ascii = (c - 0xFEE0) as u8;
        return Some(ascii.to_ascii_lowercase() as u16);
    }
    // Ideographic space & NBSP
    if c == 0x00A0 || c == 0x3000 {
        return None;
    }
    if let Some(ch) = char::from_u32(c as u32) {
        if ch.is_whitespace() {
            return None;
        }
        let mut lower = ch.to_lowercase();
        if let Some(first) = lower.next() {
            if lower.next().is_none() && (first as u32) <= 0xFFFF {
                return Some(first as u16);
            }
        }
    }
    Some(c)
}

#[inline]
fn fold_into(input: &[u16], out: &mut Vec<u16>) {
    out.clear();
    out.reserve(input.len());
    for &c in input {
        if let Some(f) = fold_char(c) {
            out.push(f);
        }
    }
}

#[inline]
fn fold_and_initials(input: &[u16], folded: &mut Vec<u16>, initials: &mut Vec<u16>) {
    folded.clear();
    initials.clear();
    folded.reserve(input.len());
    initials.reserve(input.len());
    for &c in input {
        if let Some(f) = fold_char(c) {
            folded.push(f);
            if (0xAC00..=0xD7A3).contains(&f) {
                initials.push(0x1100 + (f - 0xAC00) / 588);
            } else {
                initials.push(f);
            }
        }
    }
}

#[inline]
fn contains_slice(haystack: &[u16], needle: &[u16]) -> bool {
    if needle.is_empty() {
        return true;
    }
    if needle.len() > haystack.len() {
        return false;
    }
    let first = needle[0];
    let rest = &needle[1..];
    let limit = haystack.len() - needle.len();
    let mut i = 0;
    while i <= limit {
        if haystack[i] == first && haystack[i + 1..i + 1 + rest.len()] == *rest {
            return true;
        }
        i += 1;
    }
    false
}

#[inline]
fn is_wspace(c: u16) -> bool {
    if c < 128 {
        (c as u8).is_ascii_whitespace()
    } else {
        c == 0x00A0 || c == 0x3000 || char::from_u32(c as u32).map_or(false, char::is_whitespace)
    }
}

fn write_out(src: &[u16], out: *mut u16, cap: usize) -> usize {
    if !out.is_null() && cap > 0 {
        let n = src.len().min(cap);
        unsafe {
            core::ptr::copy_nonoverlapping(src.as_ptr(), out, n);
        }
    }
    src.len()
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_from_english(
    ptr: *const u16,
    len: usize,
    out: *mut u16,
    cap: usize,
) -> usize {
    let input = if ptr.is_null() || len == 0 {
        &[]
    } else {
        slice::from_raw_parts(ptr, len)
    };
    let res = from_english_vec(input);
    write_out(&res, out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_to_english(
    ptr: *const u16,
    len: usize,
    out: *mut u16,
    cap: usize,
) -> usize {
    let input = if ptr.is_null() || len == 0 {
        &[]
    } else {
        slice::from_raw_parts(ptr, len)
    };
    let res = to_english_vec(input);
    write_out(&res, out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_fold(
    ptr: *const u16,
    len: usize,
    out: *mut u16,
    cap: usize,
) -> usize {
    let input = if ptr.is_null() || len == 0 {
        &[]
    } else {
        slice::from_raw_parts(ptr, len)
    };
    let mut res = Vec::new();
    fold_into(input, &mut res);
    write_out(&res, out, cap)
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_initials(
    ptr: *const u16,
    len: usize,
    out: *mut u16,
    cap: usize,
) -> usize {
    let input = if ptr.is_null() || len == 0 {
        &[]
    } else {
        slice::from_raw_parts(ptr, len)
    };
    let mut folded = Vec::new();
    let mut heads = Vec::new();
    fold_and_initials(input, &mut folded, &mut heads);
    write_out(&heads, out, cap)
}

#[inline]
fn push_ascii_words(buf: &mut Vec<u8>, input: &[u16]) {
    let mut prev_space = buf.last().copied() == Some(b' ');
    for &c in input {
        if c < 128 && (c as u8).is_ascii_alphanumeric() {
            buf.push((c as u8).to_ascii_lowercase());
            prev_space = false;
        } else if !prev_space {
            buf.push(b' ');
            prev_space = true;
        }
    }
    if !prev_space {
        buf.push(b' ');
    }
}

#[inline]
fn contains_ascii_word(haystack: &[u8], pattern: &[u8]) -> bool {
    let plen = pattern.len();
    if plen + 2 > haystack.len() {
        return false;
    }
    let first = pattern[0];
    let limit = haystack.len() - plen - 1;
    let mut i = 1;
    while i <= limit {
        if haystack[i] == first
            && haystack[i - 1] == b' '
            && haystack[i + plen] == b' '
            && haystack[i..i + plen] == *pattern
        {
            return true;
        }
        i += 1;
    }
    false
}

/// The other names of a program, each after a space.
pub fn said_otherwise(name: &str, file: &str) -> String {
    let (name, file): (Vec<u16>, Vec<u16>) = (name.encode_utf16().collect(), file.encode_utf16().collect());
    let mut out = [0u16; 512];
    let length = unsafe { otb_search_aliases(name.as_ptr(), name.len(), file.as_ptr(), file.len(), out.as_mut_ptr(), out.len()) };
    String::from_utf16_lossy(&out[..length.min(out.len())])
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_aliases(
    name: *const u16,
    nlen: usize,
    id: *const u16,
    ilen: usize,
    out: *mut u16,
    cap: usize,
) -> usize {
    let n = if name.is_null() || nlen == 0 {
        &[]
    } else {
        slice::from_raw_parts(name, nlen)
    };
    let d = if id.is_null() || ilen == 0 {
        &[]
    } else {
        slice::from_raw_parts(id, ilen)
    };
    let mut hay = Vec::with_capacity(n.len() + d.len() + 4);
    hay.push(b' ');
    push_ascii_words(&mut hay, n);
    push_ascii_words(&mut hay, d);

    let mut res: Vec<u16> = Vec::new();
    for &(pat, extra) in ALIASES {
        if contains_ascii_word(&hay, pat.as_bytes()) {
            res.push(b' ' as u16);
            res.extend(extra.encode_utf16());
        }
    }
    write_out(&res, out, cap)
}

#[inline]
fn fold_into_buf(input: &[u16], buf: &mut [u16; 256]) -> Option<usize> {
    let mut len = 0usize;
    for &c in input {
        if let Some(f) = fold_char(c) {
            if len >= 256 {
                return None;
            }
            buf[len] = f;
            len += 1;
        }
    }
    Some(len)
}

#[inline]
fn fold_and_initials_buf(
    input: &[u16],
    folded: &mut [u16; 256],
    initials: &mut [u16; 256],
) -> Option<usize> {
    let mut len = 0usize;
    for &c in input {
        if let Some(f) = fold_char(c) {
            if len >= 256 {
                return None;
            }
            folded[len] = f;
            initials[len] = if (0xAC00..=0xD7A3).contains(&f) {
                0x1100 + (f - 0xAC00) / 588
            } else {
                f
            };
            len += 1;
        }
    }
    Some(len)
}

#[inline]
fn variant_matches_fast(normal: &[u16], heads: &[u16], variant: &[u16]) -> bool {
    let mut any_word = false;
    let mut i = 0;
    let n = variant.len();
    let mut stack_word = [0u16; 256];
    let mut heap_word = Vec::new();
    while i < n {
        while i < n && is_wspace(variant[i]) {
            i += 1;
        }
        if i >= n {
            break;
        }
        let start = i;
        while i < n && !is_wspace(variant[i]) {
            i += 1;
        }
        any_word = true;
        let slice = &variant[start..i];
        let w = if let Some(wlen) = fold_into_buf(slice, &mut stack_word) {
            &stack_word[..wlen]
        } else {
            fold_into(slice, &mut heap_word);
            heap_word.as_slice()
        };
        if !contains_slice(normal, w) && !contains_slice(heads, w) {
            return false;
        }
    }
    any_word
}

#[no_mangle]
pub unsafe extern "C" fn otb_search_matches(
    text: *const u16,
    tlen: usize,
    query: *const u16,
    qlen: usize,
) -> i32 {
    if text.is_null() || tlen == 0 || query.is_null() || qlen == 0 {
        return 0;
    }
    let t = slice::from_raw_parts(text, tlen);
    let q_raw = slice::from_raw_parts(query, qlen);

    // Trim spaces/tabs as Variants() does
    let mut start = 0;
    let mut end = q_raw.len();
    while start < end && (q_raw[start] == b' ' as u16 || q_raw[start] == b'\t' as u16) {
        start += 1;
    }
    while end > start && (q_raw[end - 1] == b' ' as u16 || q_raw[end - 1] == b'\t' as u16) {
        end -= 1;
    }
    let q = &q_raw[start..end];
    if q.is_empty() {
        return 0;
    }

    let mut stack_normal = [0u16; 256];
    let mut stack_heads = [0u16; 256];
    let mut heap_normal = Vec::new();
    let mut heap_heads = Vec::new();
    let (normal, heads): (&[u16], &[u16]) =
        if let Some(len) = fold_and_initials_buf(t, &mut stack_normal, &mut stack_heads) {
            (&stack_normal[..len], &stack_heads[..len])
        } else {
            fold_and_initials(t, &mut heap_normal, &mut heap_heads);
            (heap_normal.as_slice(), heap_heads.as_slice())
        };

    if variant_matches_fast(normal, heads, q) {
        return 1;
    }
    if q.len() < 2 {
        return 0;
    }
    let mut latin = false;
    let mut hangul = false;
    for &c in q {
        if (b'a' as u16..=b'z' as u16).contains(&c) || (b'A' as u16..=b'Z' as u16).contains(&c) {
            latin = true;
        } else if (0xAC00..=0xD7A3).contains(&c) || (0x3131..=0x3163).contains(&c) {
            hangul = true;
        }
    }
    if latin && !hangul {
        let ko = from_english_vec(q);
        if ko.as_slice() != q && variant_matches_fast(normal, heads, &ko) {
            return 1;
        }
    } else if hangul && !latin {
        let en = to_english_vec(q);
        if en.as_slice() != q && variant_matches_fast(normal, heads, &en) {
            return 1;
        }
    }
    0
}
