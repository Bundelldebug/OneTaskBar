//! "남은 용량", "가동 시간": how full the drives are and how long this PC has been on.

use crate::ffi::{say, wide};
use windows::core::PCWSTR;
use windows::Win32::Storage::FileSystem::{GetDiskFreeSpaceExW, GetDriveTypeW, GetLogicalDrives};
use windows::Win32::System::SystemInformation::GetTickCount64;

const FIXED: u32 = 3;

fn gigabytes(bytes: u64) -> String {
    let amount = bytes as f64 / 1024f64.powi(3);
    if amount >= 1000. { format!("{:.2} TB", amount / 1024.) } else if amount >= 100. { format!("{amount:.0} GB") } else { format!("{amount:.1} GB") }
}

/// The drives built in, of which this user may use so much.
fn drives() -> Vec<(char, u64, u64)> {
    let there = unsafe { GetLogicalDrives() };
    let mut found: Vec<(char, u64, u64)> = (0..26u8)
        .filter(|n| there >> n & 1 != 0)
        .filter_map(|n| {
            let letter = (b'A' + n) as char;
            let root = wide(&format!("{letter}:\\"));
            let (mut free, mut all) = (0, 0);
            unsafe {
                if GetDriveTypeW(PCWSTR(root.as_ptr())) != FIXED {
                    return None;
                }
                GetDiskFreeSpaceExW(PCWSTR(root.as_ptr()), Some(&mut free), Some(&mut all), None).ok()?;
            }
            Some((letter, free, all))
        })
        .collect();
    // A folder shown as a drive of its own has the very numbers of the drive it is on.
    let mut seen = std::collections::HashSet::new();
    found.retain(|(_, free, all)| seen.insert((*free, *all)));
    found
}

fn uptime(minutes: u64, lang: i32) -> String {
    let (days, hours, minutes) = (minutes / 1440, minutes / 60 % 24, minutes % 60);
    let mut parts = Vec::new();
    for (amount, unit) in [(days, ["일", " d", "日", "天"]), (hours, ["시간", " h", "時間", "小时"]), (minutes, ["분", " min", "分", "分钟"])] {
        if amount > 0 {
            parts.push(format!("{amount}{}", say(lang, unit)));
        }
    }
    if parts.is_empty() { say(lang, ["방금 켜짐", "Just started", "起動したばかり", "刚刚启动"]).into() } else { parts.join(" ") }
}

pub fn answer(text: &str, lang: i32) -> Option<String> {
    if ["가동 시간", "켜진 시간", "pc 켜진 시간", "컴퓨터 켜진 시간", "부팅 시간", "uptime", "稼働時間", "运行时间"].contains(&text) {
        return Some(uptime(unsafe { GetTickCount64() } / 60_000, lang));
    }
    if !["남은 용량", "디스크 용량", "저장 공간", "남은 공간", "disk space", "free space", "storage left", "空き容量", "剩余空间", "磁盘空间"].contains(&text) {
        return None;
    }
    let found = drives();
    (!found.is_empty()).then(|| {
        if found.len() > 2 {
            let each = found.iter().map(|(letter, free, _)| format!("{letter}: {}", gigabytes(*free))).collect::<Vec<_>>().join(" · ");
            return say(lang, ["{} 남음", "{} free", "空き {}", "剩余 {}"]).replace("{}", &each);
        }
        found
            .into_iter()
            .map(|(letter, free, all)| {
                say(lang, ["{l}: {f} 남음 / {a}", "{l}: {f} free of {a}", "{l}: 空き {f} / {a}", "{l}: 剩余 {f} / {a}"]).replace("{l}", &letter.to_string()).replace("{f}", &gigabytes(free)).replace("{a}", &gigabytes(all))
            })
            .collect::<Vec<_>>()
            .join(" · ")
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn said() {
        assert_eq!([uptime(0, 0), uptime(61, 0), uptime(2 * 1440 + 5, 0)], ["방금 켜짐", "1시간 1분", "2일 5분"]);
        assert_eq!([gigabytes(50 << 30), gigabytes(500 << 30), gigabytes(2048 << 30)], ["50.0 GB", "500 GB", "2.00 TB"]);
        assert!(answer("남은 용량", 0).unwrap().contains("C: "));
        assert_eq!(answer("용량", 0), None);
    }
}
