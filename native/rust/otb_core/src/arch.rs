//! x64 or ARM64: which of a release's setup programs belongs on this PC.

use windows::Win32::System::SystemInformation::{IMAGE_FILE_MACHINE, IMAGE_FILE_MACHINE_ARM64};
use windows::Win32::System::Threading::{GetCurrentProcess, IsWow64Process2};

const X64: &str = "OneTaskBar-Setup.exe";
const ARM64: &str = "OneTaskBar-Setup-arm64.exe";

/// Windows itself runs on ARM64. True for an x64 build under emulation as well, where the older questions
/// (GetNativeSystemInfo, PROCESSOR_ARCHITECTURE) answer x64.
fn arm64_pc() -> bool {
    let mut process = IMAGE_FILE_MACHINE::default();
    let mut native = IMAGE_FILE_MACHINE::default();
    unsafe { IsWow64Process2(GetCurrentProcess(), &mut process, Some(&mut native)) }.is_ok() && native == IMAGE_FILE_MACHINE_ARM64
}

/// 0 for a file that is not for this PC, else the higher the better. An x64 build on an ARM64 PC moves to the ARM64
/// setup as soon as a release has one; an ARM64 build never goes back to emulation.
fn rank(name: &str, arm64_pc: bool, arm64_build: bool) -> u32 {
    match name {
        ARM64 if arm64_pc => 2,
        X64 if !arm64_build => 1,
        _ => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn otb_setup_rank(name: *const u16, len: usize) -> u32 {
    if name.is_null() {
        return 0;
    }
    let name = String::from_utf16_lossy(core::slice::from_raw_parts(name, len));
    rank(&name, arm64_pc(), cfg!(target_arch = "aarch64"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_x64_pc_takes_only_the_x64_setup() {
        assert_eq!(rank(X64, false, false), 1);
        assert_eq!(rank(ARM64, false, false), 0);
    }

    #[test]
    fn an_emulated_build_prefers_arm64_and_can_stay() {
        assert!(rank(ARM64, true, false) > rank(X64, true, false));
        assert!(rank(X64, true, false) > 0);
    }

    #[test]
    fn an_arm64_build_never_takes_x64() {
        assert_eq!(rank(X64, true, true), 0);
        assert!(rank(ARM64, true, true) > 0);
    }

    #[test]
    fn other_files_are_not_setups() {
        for name in ["OneTaskBar-Portable-x64.zip", "OneTaskBar-Portable-arm64.zip", "SHA256SUMS.txt", "SHA256SUMS-arm64.txt", ""] {
            assert_eq!(rank(name, true, false) + rank(name, false, false) + rank(name, true, true), 0);
        }
    }
}
