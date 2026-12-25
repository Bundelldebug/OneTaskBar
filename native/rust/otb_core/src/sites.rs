//! "유튜브 고양이", "지도 강남역": looks for the words on one site, in the user's browser.

use crate::ffi::say;

struct Site {
    /// In front of the words asked for, or after them for those marked with "~".
    said: &'static str,
    name: [&'static str; 4],
    /// The page in Korean and in the other languages, `{}` for the words.
    page: [&'static str; 2],
}

const SITES: [Site; 11] = [
    Site { said: "유튜브|~유튜브에서|youtube|yt|ユーチューブ|油管", name: ["YouTube"; 4], page: ["https://www.youtube.com/results?search_query={}"; 2] },
    Site { said: "네이버|naver", name: ["네이버", "Naver", "NAVER", "NAVER"], page: ["https://search.naver.com/search.naver?query={}"; 2] },
    Site {
        said: "지도|~지도|네이버지도|네이버 지도|map|maps|地図|地图",
        name: ["지도", "Maps", "地図", "地图"],
        page: ["https://map.naver.com/p/search/{}", "https://www.google.com/maps/search/{}"],
    },
    Site { said: "구글|google|グーグル|谷歌", name: ["Google"; 4], page: ["https://www.google.com/search?q={}"; 2] },
    Site { said: "이미지|이미지 검색|images|画像|图片", name: ["이미지", "Images", "画像", "图片"], page: ["https://www.google.com/search?udm=2&q={}"; 2] },
    Site { said: "번역|~번역|translate|翻訳|翻译", name: ["번역", "Translate", "翻訳", "翻译"], page: ["https://translate.google.com/?sl=auto&tl=auto&op=translate&text={}"; 2] },
    Site { said: "나무위키", name: ["나무위키"; 4], page: ["https://namu.wiki/Search?q={}"; 2] },
    Site {
        said: "위키|위키백과|wiki|wikipedia|ウィキペディア|维基百科",
        name: ["위키백과", "Wikipedia", "ウィキペディア", "维基百科"],
        page: ["https://ko.wikipedia.org/w/index.php?search={}", "https://{lang}.wikipedia.org/w/index.php?search={}"],
    },
    Site { said: "깃허브|깃헙|github", name: ["GitHub"; 4], page: ["https://github.com/search?type=repositories&q={}"; 2] },
    Site { said: "사전|영어사전|dictionary|辞書|词典", name: ["사전", "Dictionary", "辞書", "词典"], page: ["https://dict.naver.com/search.dict?dicQuery={}", "https://en.wiktionary.org/w/index.php?search={}"] },
    Site { said: "쿠팡|coupang", name: ["쿠팡", "Coupang", "Coupang", "Coupang"], page: ["https://www.coupang.com/np/search?q={}"; 2] },
];

/// The words in an address: UTF-8, everything but plain letters and digits as %XX.
fn encoded(words: &str) -> String {
    let mut out = String::new();
    for byte in words.bytes() {
        if byte.is_ascii_alphanumeric() || b"-_.~".contains(&byte) {
            out.push(byte as char);
        } else {
            out += &format!("%{byte:02X}");
        }
    }
    out
}

/// What the card says and the page it opens. `lower` keeps the places of the letters of `query`.
pub fn look(query: &str, lower: fn(&str) -> String, lang: i32) -> Option<(String, String)> {
    let said = query.trim();
    let small = lower(said);
    let letters: Vec<char> = said.chars().collect();
    let total = small.chars().count();
    let mut best: Option<(&Site, String, usize)> = None;
    for site in &SITES {
        for word in site.said.split('|') {
            let (word, after) = word.strip_prefix('~').map_or((word, false), |word| (word, true));
            let size = word.chars().count();
            // A whole word, with a space between.
            let rest = if after { small.strip_suffix(word).filter(|rest| rest.ends_with(' ')) } else { small.strip_prefix(word).filter(|rest| rest.starts_with(' ')) };
            if rest.is_none() || total <= size || best.as_ref().is_some_and(|(_, _, longest)| size <= *longest) {
                continue;
            }
            let part = if after { &letters[..total - size] } else { &letters[size..] };
            let words = part.iter().collect::<String>().trim().to_string();
            if !words.is_empty() {
                best = Some((site, words, size));
            }
        }
    }
    let (site, words, _) = best?;
    let page = site.page[usize::from((1..4).contains(&lang))];
    let page = page.replace("{lang}", say(lang, ["ko", "en", "ja", "zh"])).replace("{}", &encoded(&words));
    Some((format!("{} · {words}", say(lang, site.name)), page))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::answers::lower;

    #[test]
    fn pages() {
        for (query, lang, words, page) in [
            ("유튜브 고양이", 0, "YouTube · 고양이", "https://www.youtube.com/results?search_query=%EA%B3%A0%EC%96%91%EC%9D%B4"),
            ("YT Lo-Fi & Rain", 1, "YouTube · Lo-Fi & Rain", "https://www.youtube.com/results?search_query=Lo-Fi%20%26%20Rain"),
            ("지도 abc", 0, "지도 · abc", "https://map.naver.com/p/search/abc"),
            ("abc 지도", 0, "지도 · abc", "https://map.naver.com/p/search/abc"),
            ("maps abc", 1, "Maps · abc", "https://www.google.com/maps/search/abc"),
            ("wiki rust", 2, "ウィキペディア · rust", "https://ja.wikipedia.org/w/index.php?search=rust"),
            ("네이버 지도 abc", 0, "지도 · abc", "https://map.naver.com/p/search/abc"),
        ] {
            assert_eq!(look(query, lower, lang), Some((words.into(), page.into())), "{query}");
        }
        for query in ["유튜브", "유튜브뮤직", "지도", " 번역 ", "github", "mapset a", "고양이"] {
            assert_eq!(look(query, lower, 0), None, "{query}");
        }
    }
}
