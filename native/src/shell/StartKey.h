#pragma once
#include <windows.h>

#include <functional>

namespace otb {

// The Windows key (C# VolumeKeys / StartKeyGesture): pressed and released alone it opens the native Start, and Win+S the
// native search. Every key still reaches Windows except that final Win release (and the S), which is sent again after
// an unused key (0xE8) so the Windows Start menu does not open; nothing is ever held back, so no key can stick.
class StartKey {
public:
    // What is posted to `window` as `message` (wParam), with lParam: the reverse flag, the commit flag or the key.
    // kSwitchType: a letter, digit or space typed while the switcher is up (lParam the lower-case character), to
    // narrow its cards by name; kSwitchErase: Backspace.
    enum Command { kStart, kSearch, kSwitchCycle, kSwitchFinish, kSwitchNavigate, kTaskView, kSwitchType, kSwitchErase };
    // Win+Tab is taken (and posted as kTaskView) only while this is on.
    static void SetTaskView(bool enabled);
    // Win+Ctrl+<key>, the virtual desktop shortcuts, marked so the hook leaves them alone.
    static bool DesktopChord(WORD key);
    // Which of the Windows key and Win+S open this app's screens; the others reach Windows (NativeStartKey, NativeSearch).
    static void SetStartKeys(bool start, bool search);
    // Whether the dock/topbar is currently in fullscreen mode (so a second Start-key press closes our menu instead of opening Windows Start).
    static void SetFullscreenActive(bool active);
    // Windows' own screens for the dock buttons, marked so the hook leaves them alone: Start by Ctrl+Esc (past any
    // solo-Win remapping), and Win+<key> (S search, A quick settings, N notification centre).
    static void SystemStart();
    static void SystemChord(WORD key);
    // A key the administrator helper saw while an administrator window had the keyboard (admin::Key bits). Answers bit 0
    // swallow it, bit 1 the switcher is up.
    static int Remote(DWORD key, int bits);
    // Alt+Tab is taken only while this is on (the C# switcher, off with the "Windows Alt+Tab" setting).
    static void SetSwitcher(bool enabled);
    // The strip closed on its own (a press, no windows): stop taking its keys.
    static void SwitchEnded();
    // When a volume key was last pressed (GetTickCount64), 0 for never.
    static ULONGLONG VolumeKeyAt();
    // Everything is posted, the hook itself does no work.
    StartKey(HWND window, UINT message);
    ~StartKey();
    StartKey(const StartKey&) = delete;
    StartKey& operator=(const StartKey&) = delete;

private:
    static LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l);

    static bool TrackHeldKey(bool& down, DWORD& key, bool& modifiers);
    static void HandleTabChord();
};

}  // namespace otb
