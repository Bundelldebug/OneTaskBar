//! What a window of the app shows, told to screen readers and other assistive programs (UI Automation). The windows are
//! drawn, so Windows itself sees nothing in them: the C++ side names the parts it drew and carries out a press.

use std::sync::OnceLock;
use windows::core::{implement, IUnknown, Interface, Ref, Result, BSTR};
use windows::Win32::Foundation::{HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows::Win32::System::Com::SAFEARRAY;
use windows::Win32::System::Ole::{SafeArrayCreateVector, SafeArrayDestroy, SafeArrayPutElement};
use windows::Win32::System::Variant::{VARIANT, VT_I4};
use windows::Win32::UI::Accessibility::*;
use windows::Win32::UI::WindowsAndMessaging::{GetWindowRect, GetWindowTextW, IsWindow, IsWindowVisible};
use windows_core::IUnknownImpl;

/// Takes one part: where it goes, its number, what it is, its state, where it is on the screen, its name.
pub type Add = unsafe extern "C" fn(*mut core::ffi::c_void, i32, i32, i32, *const RECT, *const u16, usize);
/// Names the parts of a window, first to last.
pub type Read = unsafe extern "C" fn(HWND, *mut core::ffi::c_void, Add);
/// Presses the part with this number. False when it is gone.
pub type Press = unsafe extern "C" fn(HWND, i32) -> bool;

const SWITCH: i32 = 1;
const TEXT: i32 = 2;
const ON: i32 = 1;
const OFF_LIMITS: i32 = 2;
const FOCUSED: i32 = 4;

static CALLS: OnceLock<(Read, Press)> = OnceLock::new();

#[derive(Clone, Debug, PartialEq)]
struct Part {
    id: i32,
    kind: i32,
    state: i32,
    at: RECT,
    name: String,
}

unsafe extern "C" fn add(into: *mut core::ffi::c_void, id: i32, kind: i32, state: i32, at: *const RECT, name: *const u16, len: usize) {
    let parts = &mut *(into as *mut Vec<Part>);
    parts.push(Part { id, kind, state, at: *at, name: crate::ffi::string(name, len) });
}

fn parts(window: HWND) -> Vec<Part> {
    let mut found: Vec<Part> = Vec::new();
    if let Some((read, _)) = CALLS.get() {
        if unsafe { IsWindowVisible(window) }.as_bool() {
            unsafe { read(window, &mut found as *mut _ as *mut _, add) };
        }
    }
    found
}

fn gone() -> windows::core::Error {
    windows::core::Error::from_hresult(windows::core::HRESULT(UIA_E_ELEMENTNOTAVAILABLE as i32))
}

/// "No such thing" is an empty answer without a fault, which this crate writes as an error made of S_OK.
fn nothing() -> windows::core::Error {
    windows::core::Error::empty()
}

fn rect(at: RECT) -> UiaRect {
    UiaRect { left: at.left.into(), top: at.top.into(), width: (at.right - at.left).max(0).into(), height: (at.bottom - at.top).max(0).into() }
}

const HOW: ProviderOptions = ProviderOptions(ProviderOptions_ServerSideProvider.0 | ProviderOptions_UseComThreading.0);

/// The window.
#[implement(IRawElementProviderSimple, IRawElementProviderFragment, IRawElementProviderFragmentRoot)]
struct Whole(HWND);

/// One part of it. What it says is read again each time: the same button may show something else by then.
#[implement(IRawElementProviderSimple, IRawElementProviderFragment, IInvokeProvider, IToggleProvider)]
struct Piece {
    window: HWND,
    id: i32,
}

fn piece(window: HWND, id: i32) -> IRawElementProviderFragment {
    Piece { window, id }.into()
}

impl Piece {
    fn part(&self) -> Result<Part> {
        parts(self.window).into_iter().find(|part| part.id == self.id).ok_or_else(gone)
    }

    fn press(&self) -> Result<()> {
        let part = self.part()?;
        if part.state & OFF_LIMITS != 0 {
            return Err(windows::core::Error::from_hresult(windows::core::HRESULT(UIA_E_ELEMENTNOTENABLED as i32)));
        }
        match CALLS.get() {
            Some((_, press)) if unsafe { press(self.window, self.id) } => Ok(()),
            _ => Err(gone()),
        }
    }
}

impl IRawElementProviderSimple_Impl for Whole_Impl {
    fn ProviderOptions(&self) -> Result<ProviderOptions> {
        Ok(HOW)
    }

    fn GetPatternProvider(&self, _: UIA_PATTERN_ID) -> Result<IUnknown> {
        Err(nothing())
    }

    fn GetPropertyValue(&self, property: UIA_PROPERTY_ID) -> Result<VARIANT> {
        Ok(match property {
            UIA_ControlTypePropertyId => VARIANT::from(UIA_PaneControlTypeId.0),
            UIA_NamePropertyId => {
                // "One TaskBar · 시작": the part after the dot is what the window is.
                let mut title = [0u16; 128];
                let length = unsafe { GetWindowTextW(self.0, &mut title) }.max(0) as usize;
                VARIANT::from(BSTR::from(String::from_utf16_lossy(&title[..length]).as_str()))
            }
            _ => VARIANT::default(),
        })
    }

    fn HostRawElementProvider(&self) -> Result<IRawElementProviderSimple> {
        unsafe { UiaHostProviderFromHwnd(self.0) }
    }
}

impl IRawElementProviderFragment_Impl for Whole_Impl {
    fn Navigate(&self, direction: NavigateDirection) -> Result<IRawElementProviderFragment> {
        let all = parts(self.0);
        let found = match direction {
            NavigateDirection_FirstChild => all.first(),
            NavigateDirection_LastChild => all.last(),
            _ => None,
        };
        found.map(|part| piece(self.0, part.id)).ok_or_else(nothing)
    }

    fn GetRuntimeId(&self) -> Result<*mut SAFEARRAY> {
        Ok(core::ptr::null_mut())
    }

    fn BoundingRectangle(&self) -> Result<UiaRect> {
        let mut at = RECT::default();
        unsafe { GetWindowRect(self.0, &mut at)? };
        Ok(rect(at))
    }

    fn GetEmbeddedFragmentRoots(&self) -> Result<*mut SAFEARRAY> {
        Ok(core::ptr::null_mut())
    }

    fn SetFocus(&self) -> Result<()> {
        Ok(())
    }

    fn FragmentRoot(&self) -> Result<IRawElementProviderFragmentRoot> {
        Ok(Whole(self.0).into())
    }
}

impl IRawElementProviderFragmentRoot_Impl for Whole_Impl {
    fn ElementProviderFromPoint(&self, x: f64, y: f64) -> Result<IRawElementProviderFragment> {
        // What was drawn last lies on top.
        let inside = |at: &RECT| x >= at.left.into() && x < at.right.into() && y >= at.top.into() && y < at.bottom.into();
        parts(self.0).iter().rev().find(|part| inside(&part.at)).map(|part| piece(self.0, part.id)).ok_or_else(nothing)
    }

    fn GetFocus(&self) -> Result<IRawElementProviderFragment> {
        parts(self.0).iter().find(|part| part.state & FOCUSED != 0).map(|part| piece(self.0, part.id)).ok_or_else(nothing)
    }
}

impl IRawElementProviderSimple_Impl for Piece_Impl {
    fn ProviderOptions(&self) -> Result<ProviderOptions> {
        Ok(HOW)
    }

    fn GetPatternProvider(&self, pattern: UIA_PATTERN_ID) -> Result<IUnknown> {
        let kind = self.part()?.kind;
        match pattern {
            UIA_InvokePatternId if kind != TEXT && kind != SWITCH => self.to_interface::<IInvokeProvider>().cast(),
            UIA_TogglePatternId if kind == SWITCH => self.to_interface::<IToggleProvider>().cast(),
            _ => Err(nothing()),
        }
    }

    fn GetPropertyValue(&self, property: UIA_PROPERTY_ID) -> Result<VARIANT> {
        let part = self.part()?;
        Ok(match property {
            UIA_ControlTypePropertyId => VARIANT::from(if part.kind == TEXT { UIA_TextControlTypeId.0 } else { UIA_ButtonControlTypeId.0 }),
            UIA_NamePropertyId => VARIANT::from(BSTR::from(part.name.as_str())),
            UIA_AutomationIdPropertyId => VARIANT::from(BSTR::from(part.id.to_string().as_str())),
            UIA_IsEnabledPropertyId => VARIANT::from(part.state & OFF_LIMITS == 0),
            UIA_IsKeyboardFocusablePropertyId => VARIANT::from(part.kind != TEXT),
            UIA_HasKeyboardFocusPropertyId => VARIANT::from(part.state & FOCUSED != 0),
            UIA_IsContentElementPropertyId | UIA_IsControlElementPropertyId => VARIANT::from(true),
            _ => VARIANT::default(),
        })
    }

    fn HostRawElementProvider(&self) -> Result<IRawElementProviderSimple> {
        Err(nothing())
    }
}

impl IRawElementProviderFragment_Impl for Piece_Impl {
    fn Navigate(&self, direction: NavigateDirection) -> Result<IRawElementProviderFragment> {
        if direction == NavigateDirection_Parent {
            return Ok(Whole(self.window).into());
        }
        let all = parts(self.window);
        let at = all.iter().position(|part| part.id == self.id).ok_or_else(gone)?;
        let found = match direction {
            NavigateDirection_NextSibling => all.get(at + 1),
            NavigateDirection_PreviousSibling => at.checked_sub(1).and_then(|before| all.get(before)),
            _ => None,
        };
        found.map(|part| piece(self.window, part.id)).ok_or_else(nothing)
    }

    fn GetRuntimeId(&self) -> Result<*mut SAFEARRAY> {
        unsafe {
            let ids = SafeArrayCreateVector(VT_I4, 0, 2);
            if ids.is_null() {
                return Err(windows::core::Error::from_hresult(windows::Win32::Foundation::E_OUTOFMEMORY));
            }
            for (index, value) in [UiaAppendRuntimeId as i32, self.id].iter().enumerate() {
                if let Err(err) = SafeArrayPutElement(ids, &(index as i32), value as *const i32 as *const _) {
                    let _ = SafeArrayDestroy(ids);
                    return Err(err);
                }
            }
            Ok(ids)
        }
    }

    fn BoundingRectangle(&self) -> Result<UiaRect> {
        Ok(rect(self.part()?.at))
    }

    fn GetEmbeddedFragmentRoots(&self) -> Result<*mut SAFEARRAY> {
        Ok(core::ptr::null_mut())
    }

    fn SetFocus(&self) -> Result<()> {
        Ok(())
    }

    fn FragmentRoot(&self) -> Result<IRawElementProviderFragmentRoot> {
        Ok(Whole(self.window).into())
    }
}

impl IInvokeProvider_Impl for Piece_Impl {
    fn Invoke(&self) -> Result<()> {
        self.press()
    }
}

impl IToggleProvider_Impl for Piece_Impl {
    fn Toggle(&self) -> Result<()> {
        self.press()
    }

    fn ToggleState(&self) -> Result<ToggleState> {
        Ok(if self.part()?.state & ON != 0 { ToggleState_On } else { ToggleState_Off })
    }
}

/// Once, before the first window is asked.
///
/// # Safety
/// Both live as long as the app.
#[no_mangle]
pub unsafe extern "C" fn otb_access_set(read: Read, press: Press) {
    let _ = CALLS.set((read, press));
}

/// The answer to WM_GETOBJECT; 0 when something else was asked for.
///
/// # Safety
/// `window` is a window of this thread.
#[no_mangle]
pub unsafe extern "C" fn otb_access_answer(window: HWND, w: WPARAM, l: LPARAM) -> LRESULT {
    if l.0 as i32 != UiaRootObjectId || CALLS.get().is_none() {
        return LRESULT(0);
    }
    let whole: IRawElementProviderSimple = Whole(window).into();
    UiaReturnRawElementProvider(window, w, l, &whole)
}

/// The keyboard is on part `id` now, or (negative) the window shows something else. Says nothing while nobody listens.
///
/// # Safety
/// As `otb_access_answer`.
#[no_mangle]
pub unsafe extern "C" fn otb_access_tell(window: HWND, id: i32) {
    if !UiaClientsAreListening().as_bool() || !IsWindow(Some(window)).as_bool() {
        return;
    }
    if id < 0 {
        let whole: IRawElementProviderSimple = Whole(window).into();
        let _ = UiaRaiseAutomationEvent(&whole, UIA_LayoutInvalidatedEventId);
    } else if let Ok(part) = piece(window, id).cast::<IRawElementProviderSimple>() {
        let _ = UiaRaiseAutomationEvent(&part, UIA_AutomationFocusChangedEventId);
    }
}

/// The window goes: Windows drops what it kept for it.
///
/// # Safety
/// As `otb_access_answer`.
#[no_mangle]
pub unsafe extern "C" fn otb_access_end(window: HWND) {
    UiaReturnRawElementProvider(window, WPARAM(0), LPARAM(0), Ref::<IRawElementProviderSimple>::default().as_ref());
}
