//! "상용구 주소 = 서울시 …" keeps a text under a name; the name alone brings it back. Kept in `snippets.json`, on this PC.

use crate::answers::{lower, OtbAnswer};
use crate::clip::text_now;
use crate::ffi::{say, string};
use serde_json::{Map, Value};
use std::path::Path;
use std::sync::Mutex;
use std::time::SystemTime;

const MOST: usize = 200;

/// What Enter does. The C++ side knows the numbers.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Task {
    Copy,
    Add,
    /// Takes what the clipboard holds when it is chosen.
    AddCopied,
    Remove,
    /// Only tells the names.
    List,
}

#[derive(Debug, PartialEq)]
pub struct Found {
    pub task: Task,
    pub name: String,
    pub text: String,
}

type Kept = Map<String, Value>;

/// The file as last read, and when it was written.
static LAST: Mutex<Option<(String, Option<SystemTime>, Kept)>> = Mutex::new(None);

fn load(path: &str) -> Kept {
    let written = std::fs::metadata(path).and_then(|facts| facts.modified()).ok();
    let mut last = LAST.lock().unwrap_or_else(|broken| broken.into_inner());
    if let Some((from, at, kept)) = last.as_ref() {
        if from == path && *at == written {
            return kept.clone();
        }
    }
    let kept: Kept = std::fs::read(path).ok().and_then(|bytes| serde_json::from_slice(&bytes).ok()).unwrap_or_default();
    *last = Some((path.into(), written, kept.clone()));
    kept
}

fn save(path: &str, kept: Kept) -> bool {
    let whole = Path::new(path).with_extension("tmp");
    let done = std::fs::write(&whole, Value::Object(kept).to_string()).and_then(|_| std::fs::rename(&whole, path)).is_ok();
    *LAST.lock().unwrap_or_else(|broken| broken.into_inner()) = None;
    done
}

/// The name as it was given, whatever the case it is asked in.
fn named<'a>(kept: &'a Kept, name: &str) -> Option<(&'a String, &'a str)> {
    let small = lower(name);
    kept.iter().find(|(each, _)| lower(each) == small).and_then(|(each, text)| Some((each, text.as_str()?)))
}

fn asked(kept: &Kept, query: &str) -> Option<Found> {
    let said = query.trim();
    let small = lower(said);
    if let Some((name, text)) = named(kept, said) {
        return Some(Found { task: Task::Copy, name: name.clone(), text: text.into() });
    }
    // As many letters off what was typed as the word has.
    let word = ["상용구", "snippet", "定型文", "短语"].into_iter().find(|word| small.strip_prefix(word).is_some_and(|rest| rest.is_empty() || rest.starts_with(' ')))?;
    let rest: String = said.chars().skip(word.chars().count()).collect();
    let rest = rest.trim();
    if rest.is_empty() {
        let names: Vec<&str> = kept.keys().map(String::as_str).collect();
        return Some(Found { task: Task::List, name: String::new(), text: names.join(", ") });
    }
    for word in ["삭제 ", "지우기 ", "delete ", "remove ", "削除 ", "删除 "] {
        if lower(rest).starts_with(word) {
            let name: String = rest.chars().skip(word.chars().count()).collect();
            return named(kept, name.trim()).map(|(name, _)| Found { task: Task::Remove, name: name.clone(), text: String::new() });
        }
    }
    let (name, text) = rest.split_once('=').map_or((rest, None), |(name, text)| (name.trim(), Some(text.trim())));
    if name.is_empty() || name.chars().count() > 40 {
        return None;
    }
    match text {
        Some("") => None,
        Some(text) => Some(Found { task: Task::Add, name: name.into(), text: text.into() }),
        None => match named(kept, name) {
            Some((name, text)) => Some(Found { task: Task::Copy, name: name.clone(), text: text.into() }),
            None => Some(Found { task: Task::AddCopied, name: name.into(), text: String::new() }),
        },
    }
}

fn words(found: &Found, lang: i32) -> String {
    let name = &found.name;
    let first = found.text.lines().find(|line| !line.trim().is_empty()).unwrap_or_default().trim();
    let more = if found.text.lines().count() > 1 { " …" } else { "" };
    match found.task {
        Task::Copy => format!("{first}{more}"),
        Task::Add => format!("{name} = {first}"),
        Task::AddCopied => say(lang, ["복사해 둔 글을 '{}' 상용구로 저장", "Keep the copied text as “{}”", "コピーした文字を「{}」として保存", "将已复制的文字保存为“{}”"]).replace("{}", name),
        Task::Remove => say(lang, ["'{}' 상용구 삭제", "Remove the snippet “{}”", "定型文「{}」を削除", "删除短语“{}”"]).replace("{}", name),
        Task::List if found.text.is_empty() => say(lang, ["'상용구 이름 = 내용'으로 저장하세요", "Type “snippet name = text” to keep one", "「定型文 名前 = 内容」で保存します", "输入“短语 名称 = 内容”即可保存"]).into(),
        Task::List => found.text.clone(),
    }
}

/// A question about the snippets, or a snippet's own name; kind 0 for anything else.
///
/// # Safety
/// `path` and `query` hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_snippet_answer(path: *const u16, path_len: usize, query: *const u16, query_len: usize, lang: i32) -> OtbAnswer {
    let kept = load(&string(path, path_len));
    match asked(&kept, &string(query, query_len)) {
        Some(found) => {
            let words = words(&found, lang);
            OtbAnswer::snippet(found.task as i32, found.name, found.text, words)
        }
        None => OtbAnswer::none(),
    }
}

/// Keeps `text` under `name`; without a text what the clipboard holds. An empty clipboard keeps nothing.
///
/// # Safety
/// The texts hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_snippet_keep(path: *const u16, path_len: usize, name: *const u16, name_len: usize, text: *const u16, text_len: usize) -> bool {
    let (path, name) = (string(path, path_len), string(name, name_len));
    let text = if text_len > 0 { string(text, text_len) } else { text_now().unwrap_or_default() };
    if text.trim().is_empty() || text.len() > 100_000 {
        return false;
    }
    let mut kept = load(&path);
    let same = named(&kept, &name).map(|(each, _)| each.clone());
    if same.is_none() && kept.len() >= MOST {
        return false;
    }
    kept.insert(same.unwrap_or(name), Value::String(text));
    save(&path, kept)
}

/// # Safety
/// The texts hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_snippet_remove(path: *const u16, path_len: usize, name: *const u16, name_len: usize) -> bool {
    let path = string(path, path_len);
    let mut kept = load(&path);
    kept.remove(&string(name, name_len)).is_some() && save(&path, kept)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn questions() {
        let mut kept = Kept::new();
        kept.insert("Home".into(), Value::String("서울시\n중구".into()));
        let ask = |query: &str| asked(&kept, query).map(|found| (found.task, found.name, found.text));
        assert_eq!(ask("home"), Some((Task::Copy, "Home".into(), "서울시\n중구".into())));
        assert_eq!(ask("상용구 HOME").map(|f| f.0), Some(Task::Copy));
        assert_eq!(ask("상용구 메일 = Me@x.kr"), Some((Task::Add, "메일".into(), "Me@x.kr".into())));
        assert_eq!(ask("상용구 서명"), Some((Task::AddCopied, "서명".into(), String::new())));
        assert_eq!(ask("상용구 삭제 home"), Some((Task::Remove, "Home".into(), String::new())));
        assert_eq!(ask("Snippet"), Some((Task::List, String::new(), "Home".into())));
        for query in ["homes", "상용구집", "상용구 = x", "상용구 이름 =", "상용구 삭제 없음", ""] {
            assert!(ask(query).is_none(), "{query}");
        }
        assert_eq!(words(&asked(&kept, "home").unwrap(), 0), "서울시 …");
    }

    #[test]
    fn kept_changed_and_removed() {
        let path = std::env::temp_dir().join(format!("otb-snippets-{}.json", std::process::id())).to_string_lossy().into_owned();
        let _ = std::fs::remove_file(&path);
        let units = |text: &str| text.encode_utf16().collect::<Vec<u16>>();
        let (at, name, big, one, two) = (units(&path), units("주소"), units("HOME"), units("a"), units("b"));
        unsafe {
            assert!(otb_snippet_keep(at.as_ptr(), at.len(), name.as_ptr(), name.len(), one.as_ptr(), 1));
            assert!(otb_snippet_keep(at.as_ptr(), at.len(), units("home").as_ptr(), 4, one.as_ptr(), 1));
            assert!(otb_snippet_keep(at.as_ptr(), at.len(), big.as_ptr(), big.len(), two.as_ptr(), 1));
            let kept = load(&path);
            assert_eq!((kept.len(), kept["home"].as_str()), (2, Some("b")));
            assert!(otb_snippet_remove(at.as_ptr(), at.len(), name.as_ptr(), name.len()) && !otb_snippet_remove(at.as_ptr(), at.len(), name.as_ptr(), name.len()));
        }
        assert_eq!(load(&path).len(), 1);
        let _ = std::fs::remove_file(&path);
    }
}
