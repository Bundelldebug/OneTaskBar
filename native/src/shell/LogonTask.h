#pragma once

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

}  // namespace otb::logon
