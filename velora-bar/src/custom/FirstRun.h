#pragma once
// the first-run guide (C# FirstRunWindow) as a glass panel like the others. Shown once per build
// that needs new connections: what needs the user's consent, its state and a key for each; "완료" records it as seen.
#include <windows.h>

#include <functional>

namespace otb::custom {
struct FirstRunHooks {
    std::function<bool()> notificationsAllowed;
    std::function<void()> linkNotifications;
    std::function<void()> openSettings;
};
// The account's elevation: an elevated start with no filtered token beside it (the built-in Administrator, or UAC
// off) can never start normally, so Windows never gives it the notification identity.
struct AccountState {
    bool elevated = false, fullOnly = false, builtIn = false;
    DWORD enableLua = 1, filterAdmin = 0;
};
AccountState ReadAccount();
// Turns on Admin Approval Mode for this account (EnableLUA, and FilterAdministratorToken for the built-in
// Administrator); takes effect after a restart.
bool EnableApprovalMode();
// After the dock is up: opens the guide a few seconds later when this build's guide was not seen yet.
void ScheduleFirstRun(FirstRunHooks hooks);
// Before the graphics go away at exit.
void EndFirstRun();
}  // namespace otb::custom
