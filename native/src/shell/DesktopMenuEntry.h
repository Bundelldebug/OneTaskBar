#pragma once
#include <string>

// C# DesktopMenuEntry: "위젯 추가" in the desktop's right-click menu, an ordinary per-user entry (Windows 11 lists it
// under "더 많은 옵션 표시"). It is written only when the user turns the switch, never on its own.
namespace otb::menu_entry {

// Whether the entry is there and opens this program.
bool Present();
// Writes or removes the entry from this process; only the copy outside the package calls it.
bool Apply(bool on);
// Has that copy do it. Returns what to tell the user. Blocks: use a worker.
std::wstring Set(bool on);

}  // namespace otb::menu_entry
