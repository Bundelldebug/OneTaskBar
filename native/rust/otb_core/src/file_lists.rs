//! "큰 파일", "최근 파일", "받은 파일": the user's files by size or by date, shown where the search shows the files it finds.

use crate::answers::lower;
use crate::ffi::{string, OtbText};
use std::cmp::Reverse;
use std::collections::BinaryHeap;
use std::os::windows::fs::MetadataExt;
use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};
use windows::core::GUID;
use windows::Win32::System::Com::CoTaskMemFree;
use windows::Win32::UI::Shell::{FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Music, FOLDERID_Pictures, FOLDERID_Videos, SHGetKnownFolderPath, KNOWN_FOLDER_FLAG};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum List {
    Large,
    Recent,
    Received,
}

const SHOWN: usize = 12;
const HIDDEN: u32 = 0x2 | 0x4; // hidden, system
const ELSEWHERE: u32 = 0x400 | 0x1000 | 0x400000; // a link to another place, or a file that is only in the cloud

fn asked(text: &str) -> Option<List> {
    const SAID: [(List, &str); 3] = [
        (List::Large, "큰 파일|큰파일|용량 큰 파일|large files|big files|大きいファイル|大文件"),
        (List::Recent, "최근 파일|최근파일|최근 수정한 파일|recent files|最近のファイル|最近的文件"),
        (List::Received, "받은 파일|받은파일|최근 다운로드|다운로드한 파일|recent downloads|ダウンロードしたファイル|最近下载"),
    ];
    let small = lower(text.trim());
    SAID.iter().find(|(_, words)| words.split('|').any(|word| word == small)).map(|(list, _)| *list)
}

fn known(id: &GUID) -> Option<PathBuf> {
    unsafe {
        let found = SHGetKnownFolderPath(id, KNOWN_FOLDER_FLAG(0), None).ok()?;
        let path = found.to_string().ok();
        CoTaskMemFree(Some(found.0 as *const _));
        path.map(PathBuf::from)
    }
}

/// The largest by `key` under these folders, within the time given.
fn first(folders: &[PathBuf], list: List, deep: usize, time: Duration) -> Vec<PathBuf> {
    let until = Instant::now() + time;
    let mut best: BinaryHeap<Reverse<(u64, PathBuf)>> = BinaryHeap::new();
    // Nearer folders first, so that running out of time leaves out the deepest ones.
    let mut waiting: std::collections::VecDeque<(PathBuf, usize)> = folders.iter().map(|folder| (folder.clone(), 0)).collect();
    while let Some((folder, depth)) = waiting.pop_front() {
        if Instant::now() > until {
            break;
        }
        let Ok(entries) = std::fs::read_dir(&folder) else { continue };
        for (n, entry) in entries.flatten().enumerate() {
            if n % 64 == 63 && Instant::now() > until {
                break;
            }
            let Ok(facts) = entry.metadata() else { continue };
            let marks = facts.file_attributes();
            if marks & (HIDDEN | ELSEWHERE) != 0 {
                continue;
            }
            if facts.is_dir() {
                let name = entry.file_name();
                // What programs keep for themselves is not what its user looks for.
                let own = name.to_string_lossy();
                if depth < deep && !own.starts_with('.') && !["node_modules", "target", "__pycache__"].contains(&own.as_ref()) {
                    waiting.push_back((entry.path(), depth + 1));
                }
                continue;
            }
            // A downloaded file keeps the date it was made elsewhere; when it came here is its creation.
            let key = match list {
                List::Large => facts.file_size(),
                List::Recent => facts.last_write_time(),
                List::Received => facts.creation_time(),
            };
            if best.len() < SHOWN || best.peek().is_some_and(|Reverse((least, _))| key > *least) {
                best.push(Reverse((key, entry.path())));
                if best.len() > SHOWN {
                    best.pop();
                }
            }
        }
    }
    // Reverse order: the smallest `Reverse` is the largest key.
    best.into_sorted_vec().into_iter().map(|Reverse((_, path))| path).collect()
}

#[no_mangle]
pub unsafe extern "C" fn otb_file_list_asked(text: *const u16, len: usize) -> bool {
    asked(&string(text, len)).is_some()
}

/// The paths, each ended by a zero, the first one first. Takes up to two seconds: for a worker.
///
/// # Safety
/// `text` holds `len` units.
#[no_mangle]
pub unsafe extern "C" fn otb_file_list(text: *const u16, len: usize) -> OtbText {
    let Some(list) = asked(&string(text, len)) else { return OtbText::EMPTY };
    let ids: &[GUID] = if list == List::Received { &[FOLDERID_Downloads] } else { &[FOLDERID_Downloads, FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Videos, FOLDERID_Pictures, FOLDERID_Music] };
    let folders: Vec<PathBuf> = ids.iter().filter_map(known).filter(|path| !path.starts_with(r"\\")).collect();
    let deep = if list == List::Received { 0 } else { 8 };
    paths(&first(&folders, list, deep, Duration::from_secs(2)))
}

pub fn downloads() -> Option<PathBuf> {
    known(&FOLDERID_Downloads)
}

/// The newest in the downloads folder, for a menu that is about to open: what a sixth of a second allows. The folder
/// itself comes first.
#[no_mangle]
pub extern "C" fn otb_received() -> OtbText {
    let Some(folder) = known(&FOLDERID_Downloads).filter(|path| !path.starts_with(r"\\") && path.is_dir()) else { return OtbText::EMPTY };
    let mut found = first(std::slice::from_ref(&folder), List::Received, 0, Duration::from_millis(160));
    // Not one a browser is still writing.
    found.retain(|path| !path.extension().is_some_and(|kind| ["crdownload", "part", "tmp", "download"].iter().any(|open| kind.eq_ignore_ascii_case(open))));
    found.truncate(8);
    found.insert(0, folder);
    paths(&found)
}

/// For the checks: the same, in one folder of the caller's.
///
/// # Safety
/// The texts hold as many units as said.
#[no_mangle]
pub unsafe extern "C" fn otb_file_list_in(folder: *const u16, folder_len: usize, text: *const u16, len: usize) -> OtbText {
    let Some(list) = asked(&string(text, len)) else { return OtbText::EMPTY };
    paths(&first(&[Path::new(&string(folder, folder_len)).to_path_buf()], list, 8, Duration::from_secs(2)))
}

fn paths(found: &[PathBuf]) -> OtbText {
    use std::os::windows::ffi::OsStrExt;
    OtbText::wide(found.iter().flat_map(|path| path.as_os_str().encode_wide().chain([0])).collect())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn largest_and_newest() {
        assert_eq!((asked("큰 파일"), asked("Recent Files"), asked("파일")), (Some(List::Large), Some(List::Recent), None));
        let root = std::env::temp_dir().join(format!("otb-lists-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        std::fs::create_dir_all(root.join("a/b")).unwrap();
        std::fs::create_dir_all(root.join(".git")).unwrap();
        for n in 0..20 {
            std::fs::write(root.join(format!("{n}.bin")), vec![0u8; n + 1]).unwrap();
        }
        std::fs::write(root.join("a/b/large.bin"), vec![0u8; 5000]).unwrap();
        std::fs::write(root.join(".git/pack"), vec![0u8; 9000]).unwrap();
        let names = |list| first(&[root.clone()], list, 8, Duration::from_secs(5)).iter().map(|p| p.file_name().unwrap().to_string_lossy().into_owned()).collect::<Vec<_>>();
        let large = names(List::Large);
        assert_eq!((large.len(), large[0].as_str(), large[1].as_str(), large[11].as_str()), (SHOWN, "large.bin", "19.bin", "9.bin"));
        assert_eq!(names(List::Received).len(), SHOWN);
        assert_eq!(first(&[root.clone()], List::Large, 0, Duration::from_secs(5))[0].file_name().unwrap(), "19.bin");
        let _ = std::fs::remove_dir_all(&root);
    }
}
