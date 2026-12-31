#pragma once
#include <windows.h>

#include <cwchar>

// Some checks are long and only partly need the real screen. "--part=screen" runs what judges pixels of the screen or needs
// the shell's desktop, "--part=rest" everything else, on a desktop of its own beside other checks (native/tools/Test-All.ps1).
// Without either both run. Every step belongs to one of the two, so that the two together are the whole check.
namespace otb::check_part {
inline bool Screen() { return !std::wcsstr(GetCommandLineW(), L"--part=rest"); }
inline bool Rest() { return !std::wcsstr(GetCommandLineW(), L"--part=screen"); }
}  // namespace otb::check_part
