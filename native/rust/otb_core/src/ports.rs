//! "포트 3000": which program of this PC waits for connections there.

use crate::ffi::say;
use std::path::Path;
use windows::core::{Owned, PWSTR};
use windows::Win32::NetworkManagement::IpHelper::{
    GetExtendedTcpTable, MIB_TCP6ROW_OWNER_PID, MIB_TCP6TABLE_OWNER_PID, MIB_TCPROW_OWNER_PID, MIB_TCPTABLE_OWNER_PID, TCP_TABLE_OWNER_PID_LISTENER,
};
use windows::Win32::Networking::WinSock::{AF_INET, AF_INET6};
use windows::Win32::System::Threading::{OpenProcess, QueryFullProcessImageNameW, PROCESS_NAME_WIN32, PROCESS_QUERY_LIMITED_INFORMATION};

/// The number after the word; the whole question, so that "포트폴리오" stays a search.
fn asked(text: &str) -> Option<u16> {
    let rest = ["포트 ", "port ", "ポート ", "端口 "].iter().find_map(|word| text.strip_prefix(word)).or_else(|| text.strip_suffix("번 포트"))?;
    let rest = rest.trim().trim_end_matches('번');
    (!rest.is_empty() && rest.bytes().all(|c| c.is_ascii_digit())).then(|| rest.parse().ok()).flatten().filter(|port| *port != 0)
}

/// One of Windows' tables: a count, then the rows.
fn table<Row: Copy>(family: u32, head: usize) -> Vec<Row> {
    let mut size = 0u32;
    unsafe {
        GetExtendedTcpTable(None, &mut size, false, family, TCP_TABLE_OWNER_PID_LISTENER, 0);
        for _ in 0..3 {
            // It may grow between the two questions.
            size += 1024;
            let mut room = vec![0u64; size as usize / 8 + 1];
            if GetExtendedTcpTable(Some(room.as_mut_ptr() as *mut _), &mut size, false, family, TCP_TABLE_OWNER_PID_LISTENER, 0) != 0 {
                continue;
            }
            let start = room.as_ptr() as *const u8;
            let count = (*(start as *const u32) as usize).min((room.len() * 8 - head) / size_of::<Row>());
            return (0..count).map(|i| (start.add(head) as *const Row).add(i).read_unaligned()).collect();
        }
    }
    Vec::new()
}

/// Windows keeps the number with its bytes turned round.
fn number(kept: u32) -> u16 {
    (kept as u16).swap_bytes()
}

fn listeners(port: u16) -> Vec<u32> {
    let four = table::<MIB_TCPROW_OWNER_PID>(AF_INET.0.into(), core::mem::offset_of!(MIB_TCPTABLE_OWNER_PID, table)).into_iter().filter(|row| number(row.dwLocalPort) == port).map(|row| row.dwOwningPid);
    let six = table::<MIB_TCP6ROW_OWNER_PID>(AF_INET6.0.into(), core::mem::offset_of!(MIB_TCP6TABLE_OWNER_PID, table)).into_iter().filter(|row| number(row.dwLocalPort) == port).map(|row| row.dwOwningPid);
    let mut found: Vec<u32> = four.chain(six).collect();
    found.sort_unstable();
    found.dedup();
    found
}

/// None for the programs of others, which Windows does not name to this one.
fn program(process: u32) -> Option<String> {
    let mut path = [0u16; 1024];
    let mut length = path.len() as u32;
    unsafe {
        let handle = Owned::new(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, process).ok()?);
        QueryFullProcessImageNameW(*handle, PROCESS_NAME_WIN32, PWSTR(path.as_mut_ptr()), &mut length).ok()?;
    }
    Some(Path::new(&String::from_utf16_lossy(&path[..length as usize])).file_name()?.to_string_lossy().into_owned())
}

/// What the card says.
pub fn answer(text: &str, lang: i32) -> Option<String> {
    let port = asked(text)?;
    let found: Vec<String> = listeners(port)
        .into_iter()
        .map(|process| match process {
            4 => format!("Windows (PID {process})"),
            _ => program(process).map_or_else(|| format!("PID {process}"), |name| format!("{name} (PID {process})")),
        })
        .collect();
    Some(if found.is_empty() {
        say(lang, ["{}번 포트를 쓰는 프로그램이 없습니다", "Nothing listens on port {}", "ポート {} を使うプログラムはありません", "没有程序使用端口 {}"]).replace("{}", &port.to_string())
    } else {
        format!("{port} · {}", found.join(", "))
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn asks() {
        assert_eq!([asked("포트 3000"), asked("port 80"), asked("8080번 포트"), asked("포트 443번")], [Some(3000), Some(80), Some(8080), Some(443)]);
        assert_eq!([asked("포트폴리오"), asked("포트 0"), asked("port 70000"), asked("포트 몇 번"), asked("port ")], [None; 5]);
    }

    #[test]
    fn finds_this_program() {
        let open = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let port = open.local_addr().unwrap().port();
        assert_eq!(listeners(port), [std::process::id()]);
        assert!(answer(&format!("포트 {port}"), 0).unwrap().contains(&format!("PID {}", std::process::id())));
        let six = std::net::TcpListener::bind("[::1]:0").unwrap();
        assert_eq!(listeners(six.local_addr().unwrap().port()), [std::process::id()]);
        drop(open);
        assert!(listeners(port).is_empty());
    }
}
