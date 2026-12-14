#pragma once
#include <windows.h>

#include <optional>

namespace otb::winupdate {

// Starts periodic off-UI-thread monitoring of pending Windows Update restart state.
void Start(HWND notifyWindow = nullptr, UINT notifyMessage = 0);
void Stop();
void RefreshNow();

// Non-blocking read of whether Windows Update requires a restart.
bool RestartPending();

// Opens Windows Update settings page.
void OpenSettings();

// Initiates shutdown or restart with SHUTDOWN_INSTALL_UPDATES when an update is pending.
bool ShutdownWithUpdate();
bool RestartWithUpdate();

// Test/fixture override so isolated checks can verify the UI without mutating Windows state.
void SetProbePending(std::optional<bool> state);

}  // namespace otb::winupdate
