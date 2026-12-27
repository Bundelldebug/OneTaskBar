#pragma once
#include <windows.h>

namespace otb {

// Taking Explorer's taskbar's place (--replace), as the C# TaskbarMask / TaskbarSpace do: the taskbar windows are kept
// alive but fully transparent and click-through, and set to hide automatically so they give up the work area. The
// state it had is written to a file first, so it comes back on exit, from the guard process after a crash, or with
// --restore. The window properties are the C# app's, so either app can undo the other's mask.
namespace takeover {

// Saves the taskbar's state (unless a saved one is waiting, after a crash) and hides it.
void Take();
// Hides it again if Explorer brought it back (after a restart of Explorer or a settings change).
// On a worker: Explorer may be slow to answer.
void Maintain();
// The same again and again until the app closes.
void StartKeeping();
// The same mask on another of Explorer's windows (the tray overflow), only while the taskbar is taken; and undone.
void MaskWindow(HWND window);
void UnmaskWindow(HWND window);
// Masks whether or not the taskbar is taken over (the notification centre while an entry is pressed there).
void Hide(HWND window);
// Back as it was; the saved state is forgotten. Safe without a Take.
void Restore();
// The taskbar's own auto-hide as the user had it (and has it set here): the dock follows it.
bool AutoHide();
void SetAutoHide(bool value);
// Shows the Windows taskbar for a while (the tray icons), or hides it again.
void Reveal(bool show);
// Keeps an auto-hidden taskbar out for a moment, still transparent, so Explorer builds its buttons; false puts it back.
// The work area changes meanwhile, so it is only for when nothing else works. One caller at a time.
void HoldOut(bool on);
// True while the pointer or the keyboard is with the shown taskbar, its overflow or one of its menus.
bool InUse();
// Starts this program as `--guard <process id>`: it waits for this process to end and restores if state is still saved.
void StartGuard();
int Guard(DWORD process);

}  // namespace takeover

}  // namespace otb
