#pragma once
#include <string>

namespace otb::logon {

// The "OneTaskBar.Native" task that starts this program at sign-in, as C# LogonStartup does for its own: no delay, so
// it does not wait behind the other startup apps as a Run value does. Task Scheduler keeps it outside the package's
// private registry, where a Run value written by this app would stay.
bool Enabled();
// Registers or removes the task for this executable; `replace` starts it as the taskbar. False when Windows refused.
bool Set(bool on, bool replace);
// Rewrites an existing task after the taskbar replacement was switched.
void Update(bool replace);
// Asks Task Scheduler to check the definition without registering anything.
bool Validate(bool replace);

// On-demand tasks (no trigger). Task Scheduler starts them outside this app's package, where its registry writes and
// an elevated child are real ones.
// Registers a least-privilege task for this executable with `arguments`, runs it once and returns whether it started.
bool RunOnce(const std::wstring& arguments);
void RemoveOnce();
// Registers (from an elevated process) a task of this user that runs `executable arguments` with the highest rights.
bool RegisterElevated(const wchar_t* name, const std::wstring& executable, const std::wstring& arguments);
bool Exists(const wchar_t* name);
bool Start(const wchar_t* name);
bool Remove(const wchar_t* name);
std::wstring CurrentSid();

}  // namespace otb::logon
