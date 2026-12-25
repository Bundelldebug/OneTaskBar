//! An app's jump list as Windows' own taskbar shows it: the files it opened lately and the tasks it offers.

use crate::ffi::{filled, slice, string, wide, OtbText};
use crate::files::{aside, open, Apartment};
use core::ffi::c_void;
use std::sync::mpsc;
use std::time::Duration;
use windows::core::{Interface, IUnknown, Result, GUID, PCWSTR, PWSTR};
use windows::Win32::Foundation::HWND;
use windows::Win32::Storage::EnhancedStorage::{PKEY_AppUserModel_ID, PKEY_AppUserModel_IsDestListSeparator, PKEY_Title};
use windows::Win32::Storage::FileSystem::{GetFileAttributesExW, GetFileExInfoStandard, WIN32_FILE_ATTRIBUTE_DATA};
use windows::Win32::System::Com::StructuredStorage::{PropVariantToBoolean, PropVariantToStringAlloc};
use windows::Win32::System::Com::{
    CoAllowSetForegroundWindow, CoCreateInstance, CoTaskMemFree, IPersistStream, IStream, CLSCTX_INPROC_SERVER, CLSCTX_LOCAL_SERVER, STGM_READ, STGM_SHARE_DENY_NONE,
};
use windows::Win32::UI::Shell::PropertiesSystem::{IPropertyStore, SHGetPropertyStoreForWindow};
use windows::Win32::UI::Shell::Common::IObjectArray;
use windows::Win32::UI::Shell::{
    ApplicationActivationManager, ApplicationDocumentLists, FOLDERID_ProgramFilesX64, FOLDERID_ProgramFilesX86, FOLDERID_Recent, FOLDERID_System, FOLDERID_Windows,
    IApplicationActivationManager, IApplicationDocumentLists, IShellItem, IShellLinkW, SHCreateStreamOnFileEx, SHGetKnownFolderPath, SHLoadIndirectString, ShellLink, ADLT_RECENT,
    AO_NONE, KF_FLAG_DEFAULT, SIGDN, SIGDN_DESKTOPABSOLUTEPARSING, SIGDN_NORMALDISPLAY,
};

const MOST_TASKS: usize = 5;
const MOST_RECENT: usize = 10;
const LARGEST: u32 = 4 * 1024 * 1024;
const SHELL_ITEM: GUID = GUID::from_u128(0x9ac9fbe1_e0a2_4ad6_b4ee_e212013ea917);

#[derive(Default, Clone, Debug)]
struct Entry {
    title: String,
    path: String, // a document; empty for a task
    file: String, // a task's program
    arguments: String,
    folder: String,
    app: String, // a task of a packaged app, started through Windows
}

#[derive(Default, Debug)]
pub struct JumpList {
    tasks: Vec<Entry>,
    recent: Vec<Entry>,
}

/// The number Windows names an app's list file by.
fn hash(id: &str) -> u64 {
    let mut crc = !0u64;
    for unit in id.encode_utf16() {
        let upper = char::from_u32(unit.into()).and_then(|c| c.to_uppercase().next()).filter(|c| (*c as u32) < 0x10000).map_or(unit, |c| c as u32 as u16);
        for byte in upper.to_le_bytes() {
            crc ^= u64::from(byte);
            for _ in 0..8 {
                crc = if crc & 1 != 0 { crc >> 1 ^ 0x92C6_4265_D321_39A4 } else { crc >> 1 };
            }
        }
    }
    crc
}

/// The file an app's own list is kept in, without its folder.
fn list_file(id: &str) -> String {
    format!("{:x}.customDestinations-ms", hash(id))
}

fn known_folder(id: &GUID) -> Option<String> {
    unsafe { taken(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, None).ok()?) }
}

/// A text Windows made, given back to it.
unsafe fn taken(text: PWSTR) -> Option<String> {
    let kept = text.to_string().ok();
    CoTaskMemFree(Some(text.0 as *const c_void));
    kept.filter(|text| !text.is_empty())
}

/// The names Windows may keep the app's list under: its windows' ids, its own id and its program's path, with Windows'
/// folders written as their ids.
fn ids(app: &str, program: &str, windows: &[isize]) -> Vec<String> {
    let mut found: Vec<String> = Vec::new();
    let mut add = |id: String| {
        if !id.is_empty() && !found.iter().any(|have| have.eq_ignore_ascii_case(&id)) {
            found.push(id);
        }
    };
    for window in windows.iter().take(4) {
        let id = unsafe { SHGetPropertyStoreForWindow::<IPropertyStore>(HWND(*window as *mut c_void)) }.ok().and_then(|store| text_of(&store, &PKEY_AppUserModel_ID));
        add(id.unwrap_or_default());
    }
    add(app.into());
    if program.contains('\\') {
        for (folder, name) in [
            (FOLDERID_System, "{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}"),
            (FOLDERID_ProgramFilesX64, "{6D809377-6AF0-444B-8957-A3773F02200E}"),
            (FOLDERID_ProgramFilesX86, "{7C5A40EF-A0FB-4BFC-874A-C0F2E0B9FA8E}"),
            (FOLDERID_Windows, "{F38BF404-1D43-42F2-9305-67DE0B28FC23}"),
        ] {
            let Some(folder) = known_folder(&folder) else { continue };
            let inside = program.get(..folder.len()).is_some_and(|start| start.eq_ignore_ascii_case(&folder)) && program[folder.len()..].starts_with('\\');
            if inside {
                add(format!("{name}{}", &program[folder.len()..]));
                break;
            }
        }
        add(program.into());
    }
    found
}

fn text_of(store: &IPropertyStore, key: &windows::Win32::Foundation::PROPERTYKEY) -> Option<String> {
    unsafe {
        let value = store.GetValue(key).ok()?;
        if value.is_empty() {
            return None;
        }
        taken(PropVariantToStringAlloc(&value).ok()?)
    }
}

fn leaf(path: &str) -> String {
    path.rsplit(['\\', '/']).next().filter(|name| !name.is_empty()).unwrap_or(path).into()
}

/// What a getter of a shortcut fills in.
fn got(fill: impl FnOnce(&mut [u16]) -> Result<()>) -> String {
    let mut buffer = [0u16; 2048];
    if fill(&mut buffer).is_ok() { filled(&buffer) } else { String::new() }
}

fn from_link(link: &IShellLinkW) -> Option<Entry> {
    let mut entry = Entry::default();
    unsafe {
        if let Ok(store) = link.cast::<IPropertyStore>() {
            if store.GetValue(&PKEY_AppUserModel_IsDestListSeparator).and_then(|value| PropVariantToBoolean(&value)).is_ok_and(|on| on.as_bool()) {
                return None;
            }
            entry.title = text_of(&store, &PKEY_Title).unwrap_or_default();
            entry.app = text_of(&store, &PKEY_AppUserModel_ID).unwrap_or_default();
        }
        if entry.title.starts_with('@') {
            // A name kept in the program's resources.
            let name = wide(&entry.title);
            entry.title = got(|buffer| SHLoadIndirectString(PCWSTR(name.as_ptr()), buffer, None));
        }
        entry.file = got(|buffer| link.GetPath(buffer, core::ptr::null_mut(), 0));
        entry.arguments = got(|buffer| link.GetArguments(buffer));
        entry.folder = got(|buffer| link.GetWorkingDirectory(buffer));
        if entry.title.is_empty() {
            entry.title = got(|buffer| link.GetDescription(buffer));
        }
        if entry.title.is_empty() {
            entry.title = leaf(&entry.file);
        }
    }
    (!entry.title.is_empty() && (!entry.file.is_empty() || entry.app.contains('!'))).then_some(entry)
}

fn from_object(object: &IUnknown) -> Option<Entry> {
    if let Ok(link) = object.cast::<IShellLinkW>() {
        return from_link(&link);
    }
    let item: IShellItem = object.cast().ok()?;
    let name = |kind: SIGDN| unsafe { item.GetDisplayName(kind).ok().and_then(|text| taken(text)) };
    let path = name(SIGDN_DESKTOPABSOLUTEPARSING)?;
    Some(Entry { title: name(SIGDN_NORMALDISPLAY).unwrap_or_else(|| leaf(&path)), path, ..Default::default() })
}

/// CustomDestinations: version, count of groups, reserved; a group is its kind (0 named, 1 Windows' own, 2 tasks), then
/// for a named one its name; both others hold a count and that many saved shell objects, and end with a mark.
struct Reader<'a>(&'a IStream);

impl Reader<'_> {
    const END: u32 = 0xBABF_FBAB;

    fn bytes(&self, into: &mut [u8]) -> Option<()> {
        let mut read = 0u32;
        unsafe { self.0.Read(into.as_mut_ptr() as *mut c_void, into.len() as u32, Some(&mut read)) }.ok().ok()?;
        (read as usize == into.len()).then_some(())
    }

    fn number(&self) -> Option<u32> {
        let mut bytes = [0u8; 4];
        self.bytes(&mut bytes)?;
        Some(u32::from_le_bytes(bytes))
    }

    /// What is whole is kept, wherever the file ends.
    fn groups(&self, list: &mut JumpList) -> Option<()> {
        let (version, count) = (self.number()?, self.number()?);
        self.number()?;
        if version != 2 || count > 64 {
            return None;
        }
        (0..count).try_for_each(|_| self.group(list))
    }

    fn group(&self, list: &mut JumpList) -> Option<()> {
        let kind = self.number()?;
        match kind {
            0 => {
                let mut length = [0u8; 2];
                self.bytes(&mut length)?;
                let length = usize::from(u16::from_le_bytes(length));
                self.bytes(&mut vec![0u8; (length <= 1024).then_some(length * 2)?])?;
            }
            1 | 2 => {}
            _ => return None,
        }
        let count = self.number()?;
        if kind != 1 {
            for _ in 0..(count <= 256).then_some(count)? {
                self.object(kind == 2, list)?;
            }
        }
        (self.number()? == Self::END).then_some(())
    }

    fn object(&self, task: bool, list: &mut JumpList) -> Option<()> {
        let mut id = [0u8; 16];
        self.bytes(&mut id)?;
        let part = |from: usize| u16::from_le_bytes([id[from], id[from + 1]]);
        let class = GUID::from_values(u32::from_le_bytes([id[0], id[1], id[2], id[3]]), part(4), part(6), [id[8], id[9], id[10], id[11], id[12], id[13], id[14], id[15]]);
        // Only what Windows' own lists hold is ever created from the file.
        if class != ShellLink && class != SHELL_ITEM {
            return None;
        }
        let object: IPersistStream = unsafe { CoCreateInstance(&class, None, CLSCTX_INPROC_SERVER) }.ok()?;
        unsafe { object.Load(self.0) }.ok()?;
        let (into, most) = if task { (&mut list.tasks, MOST_TASKS) } else { (&mut list.recent, MOST_RECENT) };
        if into.len() < most {
            into.extend(object.cast().ok().as_ref().and_then(from_object));
        }
        Some(())
    }
}

fn read_own(id: &str, list: &mut JumpList) -> Option<()> {
    let path = wide(&format!("{}\\CustomDestinations\\{}", known_folder(&FOLDERID_Recent)?, list_file(id)));
    let mut data = WIN32_FILE_ATTRIBUTE_DATA::default();
    unsafe {
        GetFileAttributesExW(PCWSTR(path.as_ptr()), GetFileExInfoStandard, &mut data as *mut _ as *mut c_void).ok()?;
        if data.nFileSizeHigh != 0 || data.nFileSizeLow > LARGEST {
            return None;
        }
        let stream = SHCreateStreamOnFileEx(PCWSTR(path.as_ptr()), (STGM_READ | STGM_SHARE_DENY_NONE).0, 0, false, None).ok()?;
        Reader(&stream).groups(list)
    }
}

fn read_documents(id: &str, list: &mut JumpList) -> Result<()> {
    unsafe {
        let lists: IApplicationDocumentLists = CoCreateInstance(&ApplicationDocumentLists, None, CLSCTX_INPROC_SERVER)?;
        lists.SetAppID(PCWSTR(wide(id).as_ptr()))?;
        let found: IObjectArray = lists.GetList(ADLT_RECENT, MOST_RECENT as u32)?;
        for i in 0..found.GetCount()? {
            if list.recent.len() < MOST_RECENT {
                list.recent.extend(found.GetAt::<IUnknown>(i).ok().as_ref().and_then(from_object));
            }
        }
    }
    Ok(())
}

fn read(ids: &[String]) -> JumpList {
    let mut list = JumpList::default();
    for id in ids {
        read_own(id, &mut list);
        if !list.tasks.is_empty() || !list.recent.is_empty() {
            break;
        }
    }
    for id in ids {
        let before = list.recent.len();
        let _ = read_documents(id, &mut list);
        if list.recent.len() > before {
            break;
        }
    }
    list
}

fn run(entry: &Entry) -> bool {
    let units = |text: &str| text.encode_utf16().collect::<Vec<u16>>();
    if !entry.path.is_empty() {
        return open(&units(&entry.path), None, None);
    }
    if !entry.file.is_empty() {
        return open(&units(&entry.file), Some(&units(&entry.arguments)), Some(&units(&entry.folder)));
    }
    unsafe {
        CoCreateInstance::<_, IApplicationActivationManager>(&ApplicationActivationManager, None, CLSCTX_LOCAL_SERVER).is_ok_and(|manager| {
            let _ = CoAllowSetForegroundWindow(&manager, None);
            manager.ActivateApplication(PCWSTR(wide(&entry.app).as_ptr()), PCWSTR(wide(&entry.arguments).as_ptr()), AO_NONE).is_ok()
        })
    }
}

/// Reads the list on a worker; null past `wait` milliseconds (a file on a sleeping network drive), and the menu opens
/// without it.
///
/// # Safety
/// The pointers hold as many items as said.
#[no_mangle]
pub unsafe extern "C" fn otb_jump_read(
    app: *const u16, app_len: usize, program: *const u16, program_len: usize, windows: *const *mut c_void, count: usize, wait: u32,
) -> *mut JumpList {
    let (app, program) = (string(app, app_len), string(program, program_len));
    let windows: Vec<isize> = slice(windows, count).iter().map(|window| *window as isize).collect();
    let (done, ready) = mpsc::channel();
    aside("jump list", move || {
        let _com = Apartment::enter();
        let _ = done.send(read(&ids(&app, &program, &windows)));
    });
    ready.recv_timeout(Duration::from_millis(wait.into())).map_or(core::ptr::null_mut(), |list| Box::into_raw(Box::new(list)))
}

/// # Safety
/// `list` comes from `otb_jump_read` and is given back once.
#[no_mangle]
pub unsafe extern "C" fn otb_jump_free(list: *mut JumpList) {
    if !list.is_null() {
        drop(Box::from_raw(list));
    }
}

unsafe fn entry<'a>(list: *const JumpList, task: bool, index: usize) -> Option<&'a Entry> {
    let list = list.as_ref()?;
    if task { list.tasks.get(index) } else { list.recent.get(index) }
}

/// The entry's name; empty past the last one.
///
/// # Safety
/// `list` comes from `otb_jump_read`, or is null.
#[no_mangle]
pub unsafe extern "C" fn otb_jump_title(list: *const JumpList, task: bool, index: usize) -> OtbText {
    entry(list, task, index).map_or(OtbText::EMPTY, |entry| entry.title.as_str().into())
}

/// The document's path; empty for an entry that is run instead.
///
/// # Safety
/// `list` comes from `otb_jump_read`, or is null.
#[no_mangle]
pub unsafe extern "C" fn otb_jump_path(list: *const JumpList, index: usize) -> OtbText {
    entry(list, false, index).map_or(OtbText::EMPTY, |entry| entry.path.as_str().into())
}

/// # Safety
/// `list` comes from `otb_jump_read`, or is null.
#[no_mangle]
pub unsafe extern "C" fn otb_jump_run(list: *const JumpList, task: bool, index: usize) -> bool {
    entry(list, task, index).is_some_and(run)
}


#[cfg(test)]
mod tests {
    use super::*;
    use windows::Win32::Foundation::{HGLOBAL, VARIANT_TRUE};
    use windows::Win32::System::Com::StructuredStorage::{CreateStreamOnHGlobal, PROPVARIANT};
    use windows::Win32::System::Com::{STREAM_SEEK_END, STREAM_SEEK_SET};

    #[test]
    fn list_names() {
        assert_eq!(list_file("Microsoft.Windows.Explorer"), "f01b4d95cf55d32a.customDestinations-ms");
        assert_eq!(list_file("msedge"), list_file("MSEdge"));
        let notepad = format!("{}\\notepad.exe", known_folder(&FOLDERID_System).unwrap());
        assert_eq!(list_file(&ids("", &notepad, &[])[0]), "9b9cdc69c1c24e2b.customDestinations-ms");
    }

    fn put(stream: &IStream, bytes: &[u8]) {
        unsafe { stream.Write(bytes.as_ptr() as *const c_void, bytes.len() as u32, None) }.ok().unwrap();
    }

    fn put_link(stream: &IStream, title: Option<&str>, arguments: &str) {
        unsafe {
            let link: IShellLinkW = CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER).unwrap();
            let store: IPropertyStore = link.cast().unwrap();
            match title {
                Some(title) => {
                    link.SetPath(PCWSTR(wide("C:\\Windows\\System32\\notepad.exe").as_ptr())).unwrap();
                    link.SetArguments(PCWSTR(wide(arguments).as_ptr())).unwrap();
                    store.SetValue(&PKEY_Title, &PROPVARIANT::from(title)).unwrap();
                }
                None => store.SetValue(&PKEY_AppUserModel_IsDestListSeparator, &PROPVARIANT::from(VARIANT_TRUE.as_bool())).unwrap(),
            }
            store.Commit().unwrap();
            put(stream, &[0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46]);
            link.cast::<IPersistStream>().unwrap().Save(stream, true).unwrap();
        }
    }

    /// A list saved as Windows saves it: a named group and two tasks with a separator between them.
    #[test]
    fn groups_and_tasks() {
        let _com = Apartment::enter();
        let stream = unsafe { CreateStreamOnHGlobal(HGLOBAL::default(), true) }.unwrap();
        let number = |value: u32| put(&stream, &value.to_le_bytes());
        [2, 2, 0, 0].into_iter().for_each(number);
        put(&stream, &4u16.to_le_bytes());
        put(&stream, &"Last".encode_utf16().flat_map(u16::to_le_bytes).collect::<Vec<_>>());
        number(1);
        put_link(&stream, Some("notes.txt"), "notes.txt");
        number(Reader::END);
        number(2);
        number(3);
        put_link(&stream, Some("New window"), "--new");
        put_link(&stream, None, "");
        put_link(&stream, Some("Private window"), "--private");
        number(Reader::END);
        let read = || {
            unsafe { stream.Seek(0, STREAM_SEEK_SET, None) }.unwrap();
            let mut list = JumpList::default();
            Reader(&stream).groups(&mut list);
            list
        };
        let list = read();
        assert_eq!(list.recent.iter().map(|e| e.title.as_str()).collect::<Vec<_>>(), ["notes.txt"]);
        assert_eq!(list.tasks.iter().map(|e| (e.title.as_str(), e.arguments.as_str())).collect::<Vec<_>>(), [("New window", "--new"), ("Private window", "--private")]);
        // Cut short in the middle of a task: what was whole stays, nothing breaks.
        let mut end = 0u64;
        unsafe { stream.Seek(0, STREAM_SEEK_END, Some(&mut end)).unwrap() };
        unsafe { stream.SetSize(end / 2).unwrap() };
        let cut = read();
        assert!(cut.recent.len() == 1 && cut.tasks.len() < 2);
    }
}
