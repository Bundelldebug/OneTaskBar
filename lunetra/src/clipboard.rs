use serde_json::{Value, json};
use std::ptr::null_mut;
use windows::ApplicationModel::DataTransfer::{
    Clipboard, ClipboardHistoryItemsResultStatus as Status,
    SetHistoryItemAsContentStatus as Restored, StandardDataFormats,
};
use windows_sys::Win32::{
    Foundation::HWND,
    Graphics::{Dwm::DwmFlush, Gdi::*},
    System::{DataExchange::*, Ole::CF_BITMAP},
    UI::WindowsAndMessaging::*,
};

// Explicit requests from the foreground clipboard panel only. Never poll history.
// Restore by identifier, since indices may change between preview and click.
pub fn history(select: Option<&str>) -> windows::core::Result<Value> {
    let history = Clipboard::GetHistoryItemsAsync()?.get()?;
    match history.Status()? {
        Status::ClipboardHistoryDisabled => {
            return Ok(json!({"message":"이 PC에서 클립보드 기록이 꺼져 있습니다."}));
        }
        Status::Success => {}
        _ => return Ok(json!({"message":"클립보드 기록에 접근할 수 없습니다."})),
    }
    let text = StandardDataFormats::Text()?;
    let mut entries = vec![];
    for item in history.Items()?.into_iter().take(25) {
        let id = item.Id()?.to_string_lossy();
        if let Some(key) = select {
            if key != id {
                continue;
            }
            if Clipboard::SetHistoryItemAsContent(&item)? == Restored::Success {
                return Ok(json!({"copied":true}));
            }
            break;
        }
        let Ok(view) = item.Content() else {
            continue;
        };
        let label = if view.Contains(&text).unwrap_or(false) {
            let Ok(value) = view.GetTextAsync().and_then(|op| op.get()) else {
                continue;
            };
            value
                .to_string_lossy()
                .chars()
                .take(120)
                .collect::<String>()
        } else {
            "이미지 또는 파일".into()
        };
        entries.push(json!({"id":id,"label":label}));
    }
    if select.is_some() {
        return Ok(json!({"message":"기록이 변경되었습니다. 다시 열어 주세요."}));
    }
    Ok(json!({"entries":entries}))
}

// A single user-initiated primary-screen copy. Ownership transfers to Windows
// only if SetClipboardData succeeds. No file or application cache is created.
pub fn copy_primary(owner: HWND) -> bool {
    unsafe {
        DwmFlush();
        let screen = GetDC(null_mut());
        if screen.is_null() {
            return false;
        }
        let dc = CreateCompatibleDC(screen);
        let w = GetSystemMetrics(SM_CXSCREEN);
        let h = GetSystemMetrics(SM_CYSCREEN);
        let image = CreateCompatibleBitmap(screen, w, h);
        let mut copied = false;
        if !dc.is_null() && !image.is_null() {
            let old = SelectObject(dc, image);
            if !old.is_null() {
                copied = BitBlt(dc, 0, 0, w, h, screen, 0, 0, SRCCOPY | CAPTUREBLT) != 0;
                SelectObject(dc, old);
            }
        }
        if !dc.is_null() {
            DeleteDC(dc);
        }
        ReleaseDC(null_mut(), screen);
        if copied && OpenClipboard(owner) != 0 {
            let transferred =
                EmptyClipboard() != 0 && !SetClipboardData(CF_BITMAP as u32, image).is_null();
            CloseClipboard();
            if transferred {
                return true;
            }
        }
        if !image.is_null() {
            DeleteObject(image);
        }
        false
    }
}
