//! Copy-only OLE drags. Never put drag content on the clipboard or in a staging folder.
use crate::clip::bytes_of;
use windows::core::{implement, Owned, BOOL, HRESULT};
use windows::Win32::Foundation::*;
use windows::Win32::System::Com::{
    IDataObject, DVASPECT_CONTENT, FORMATETC, STGMEDIUM, STGMEDIUM_0, TYMED_HGLOBAL,
};
use windows::Win32::System::DataExchange::RegisterClipboardFormatW;
use windows::Win32::System::Memory::{GlobalAlloc, GlobalLock, GlobalUnlock, GMEM_MOVEABLE};
use windows::Win32::System::Ole::*;
use windows::Win32::System::SystemServices::{MK_LBUTTON, MK_MBUTTON, MODIFIERKEYS_FLAGS};
use windows::Win32::UI::Shell::{
    SHCreateDataObject, CFSTR_FILECONTENTS, CFSTR_FILEDESCRIPTORW, FD_FILESIZE,
    FILEGROUPDESCRIPTORW,
};

#[implement(IDropSource)]
struct Source { button: MODIFIERKEYS_FLAGS }

impl IDropSource_Impl for Source_Impl {
    fn QueryContinueDrag(&self, escape: BOOL, keys: MODIFIERKEYS_FLAGS) -> HRESULT {
        if escape.as_bool() {
            DRAGDROP_S_CANCEL
        } else if keys.0 & self.button.0 == 0 {
            DRAGDROP_S_DROP
        } else {
            S_OK
        }
    }
    fn GiveFeedback(&self, _: DROPEFFECT) -> HRESULT {
        DRAGDROP_S_USEDEFAULTCURSORS
    }
}

struct Apartment;
impl Apartment {
    fn enter() -> Option<Self> {
        unsafe { OleInitialize(None).ok()? };
        Some(Self)
    }
}
impl Drop for Apartment {
    fn drop(&mut self) {
        unsafe { OleUninitialize() };
    }
}

fn format(id: u16, index: i32) -> FORMATETC {
    FORMATETC {
        cfFormat: id,
        dwAspect: DVASPECT_CONTENT.0,
        lindex: index,
        tymed: TYMED_HGLOBAL.0 as u32,
        ..Default::default()
    }
}

fn add(data: &IDataObject, fmt: FORMATETC, parts: &[&[u8]]) -> Option<()> {
    if fmt.cfFormat == 0 {
        return None;
    }
    let size = parts.iter().map(|p| p.len()).sum();
    unsafe {
        let memory: Owned<HGLOBAL> = Owned::new(GlobalAlloc(GMEM_MOVEABLE, size).ok()?);
        let mut pos = GlobalLock(*memory).cast::<u8>();
        if pos.is_null() {
            return None;
        }
        for bytes in parts {
            std::ptr::copy_nonoverlapping(bytes.as_ptr(), pos, bytes.len());
            pos = pos.add(bytes.len());
        }
        let _ = GlobalUnlock(*memory);
        let medium = STGMEDIUM {
            tymed: fmt.tymed,
            u: STGMEDIUM_0 { hGlobal: *memory },
            ..Default::default()
        };
        data.SetData(&fmt, &medium, true).ok()?;
        std::mem::forget(memory);
    }
    Some(())
}

fn object() -> Option<IDataObject> {
    unsafe { SHCreateDataObject(None, None, None).ok() }
}

fn picture(dib: &[u32]) -> Option<IDataObject> {
    let data = object()?;
    let bytes = bytes_of(dib);
    add(&data, format(CF_DIB.0, -1), &[bytes])?;
    // Explorer accepts a virtual file. Its pixel payload is identical to the DIB.
    let size = 14 + bytes.len() as u32;
    let mut group = FILEGROUPDESCRIPTORW {
        cItems: 1,
        ..Default::default()
    };
    group.fgd[0].dwFlags = FD_FILESIZE.0 as u32;
    group.fgd[0].nFileSizeLow = size;
    let name: Vec<_> = "One TaskBar.bmp".encode_utf16().collect();
    let mut file_name = [0u16; 260];
    file_name[..name.len()].copy_from_slice(&name);
    group.fgd[0].cFileName = file_name;
    let contents = unsafe { RegisterClipboardFormatW(CFSTR_FILECONTENTS) } as u16;
    let descriptor = unsafe { RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW) } as u16;
    let offset = 14u32 + dib[0];
    add(
        &data,
        format(contents, 0),
        &[
            b"BM",
            &size.to_le_bytes(),
            &[0; 4],
            &offset.to_le_bytes(),
            bytes,
        ],
    )?;
    add(&data, format(descriptor, -1), &[bytes_of(&[group])])?;
    Some(data)
}

fn run(make: impl FnOnce() -> Option<IDataObject>, button: MODIFIERKEYS_FLAGS) -> bool {
    let Some(_ole) = Apartment::enter() else {
        return false;
    };
    let Some(data) = make() else { return false };
    let source: IDropSource = Source { button }.into();
    let mut effect = DROPEFFECT_NONE;
    let hr = unsafe { DoDragDrop(&data, &source, DROPEFFECT_COPY, &mut effect) };
    hr == DRAGDROP_S_DROP && effect == DROPEFFECT_COPY
}

pub fn image(dib: &[u32], middle: bool) -> bool {
    run(
        || picture(dib),
        if middle { MK_MBUTTON } else { MK_LBUTTON },
    )
}

fn text_data(text: &[u16]) -> Option<IDataObject> {
    let data = object()?;
    add(
        &data,
        format(CF_UNICODETEXT.0, -1),
        &[bytes_of(text), &[0; 2]],
    )?;
    Some(data)
}

#[no_mangle]
pub unsafe extern "C" fn otb_drag_text(ptr: *const u16, len: usize) -> bool {
    if ptr.is_null() || len == 0 || len > 20000 {
        return false;
    }
    let text = std::slice::from_raw_parts(ptr, len);
    run(|| text_data(text), MK_LBUTTON)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn read(data: &IDataObject, id: u16, index: i32) -> Vec<u8> {
        unsafe {
            let mut m = data.GetData(&format(id, index)).unwrap();
            let handle = m.u.hGlobal;
            let ptr = GlobalLock(handle);
            assert!(!ptr.is_null());
            let bytes = std::slice::from_raw_parts(
                ptr.cast::<u8>(),
                windows::Win32::System::Memory::GlobalSize(handle),
            )
            .to_vec();
            let _ = GlobalUnlock(handle);
            ReleaseStgMedium(&mut m);
            bytes
        }
    }
    #[test]
    fn virtual_file_and_bitmap_have_identical_pixels() {
        let _ole = Apartment::enter().unwrap();
        let dib = crate::clip::marked_bitmap(&[0x123456, 0xff0000], 2, 1, &Default::default());
        let data = picture(&dib).unwrap();
        let bmp = read(
            &data,
            unsafe { RegisterClipboardFormatW(CFSTR_FILECONTENTS) } as u16,
            0,
        );
        assert_eq!(&bmp[..2], b"BM");
        assert_eq!(&bmp[14..62], bytes_of(&dib));
        assert_eq!(&read(&data, CF_DIB.0, -1)[..48], bytes_of(&dib));
        let group = read(
            &data,
            unsafe { RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW) } as u16,
            -1,
        );
        assert_eq!(&group[..4], &1u32.to_le_bytes());
        assert!(group
            .windows(30)
            .any(|part| part == bytes_of(&"One TaskBar.bmp".encode_utf16().collect::<Vec<_>>())));
    }
    #[test]
    fn unicode_and_cancel() {
        let _ole = Apartment::enter().unwrap();
        let text: Vec<_> = "서울 🏔".encode_utf16().collect();
        let data = text_data(&text).unwrap();
        let bytes = read(&data, CF_UNICODETEXT.0, -1);
        assert!(bytes.starts_with(bytes_of(&text)));
        assert_eq!(&bytes[text.len() * 2..text.len() * 2 + 2], &[0, 0]);
        let source: IDropSource = Source { button: MK_MBUTTON }.into();
        unsafe {
            assert_eq!(source.QueryContinueDrag(false, MK_MBUTTON), S_OK);
            assert_eq!(
                source.QueryContinueDrag(true, MK_MBUTTON),
                DRAGDROP_S_CANCEL
            );
            assert_eq!(source.QueryContinueDrag(false, MK_LBUTTON), DRAGDROP_S_DROP);
        }
    }
}
