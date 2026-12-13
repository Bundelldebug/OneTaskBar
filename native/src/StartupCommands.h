#pragma once
#include <memory>
#include <optional>
#include <string>

namespace otb {
class Island;
class Dock;
class AppControl;

namespace startup {
// A handled command can legitimately return zero. Absence continues normal startup.
std::optional<int> RunProbeCommand(const std::wstring& arguments);
void RunDockProbe(Dock& dock);
void ReloadPopupPolicy(bool replace);
void ReloadStartKeys();
int RunShell(const std::wstring& arguments, bool replace,
             std::unique_ptr<Island>& island, std::unique_ptr<AppControl>& control);
}
}
