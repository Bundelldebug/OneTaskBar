#pragma once
#include <windows.h>

#include <string>
#include <vector>

// Coming back after an end nobody asked for: a crash (the guard notices it), an error that ended the app, or a graphics
// device Windows took away. At most three times in ten minutes; after that the Windows taskbar stays and the user is told.
namespace otb::recovery {

// The app's own word for "start me again", as an exit code and as the message loop's result.
constexpr int kRestart = 75;

// True for a crash. A normal end, the emergency exit (0), Task Manager (1) and a sign-out are not one.
bool Crashed(DWORD exitCode);
// Whether one more start is allowed `now` (milliseconds), after the earlier ones in `starts`; adds it when it is.
bool Allow(std::vector<ULONGLONG>& starts, ULONGLONG now);
// Starts this program with `arguments`, or tells the user when it already came back too often.
void StartAgain(const std::wstring& arguments);

// True when `hr` says the drawing device is gone.
bool DeviceGone(HRESULT hr);
// The drawing device is gone: ends the message loop with kRestart. Every picture, brush and surface belongs to the lost
// device, so a new process replaces them all. Later calls do nothing. UI thread only.
void DeviceLost(HRESULT hr);

// For the recovery check only (needs ONETASKBAR_DATA_FOLDER): ONETASKBAR_FAULT = device, crash or error, some seconds
// after the start (a timer of `window`, whose procedure calls RaiseFault).
constexpr UINT_PTR kFaultTimer = 77;
void ArmFault(HWND window);
void RaiseFault();
// The policy above, without starting anything.
bool SelfTest();

}  // namespace otb::recovery
