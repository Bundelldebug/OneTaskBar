#pragma once
#include <windows.h>

#include <functional>
#include <initializer_list>
#include <string>

namespace otb {

// The Windows key (C# VolumeKeys / StartKeyGesture): pressed and released alone it opens the native Start, and Win+S the
// native search. Every key still reaches Windows except that final Win release (and the S), which is sent again after
// an unused key (0xE8) so the Windows Start menu does not open. Only over a fullscreen window is the Windows key kept
// back, until another key makes it a shortcut and it is sent first.
class StartKey {
public:
    // What is posted to `window` as `message` (wParam), with lParam: the reverse flag, the commit flag or the key.
    // kSwitchType: a letter, digit or space typed while the switcher is up (lParam the lower-case character), to
    // narrow its cards by name; kSwitchErase: Backspace.
    // kDockApp: Win+1 to Win+0, lParam the app's place in the dock and 0x100 for one more window (Shift).
    enum Command { kStart, kSearch, kDockApp, kSwitchCycle, kSwitchFinish, kSwitchNavigate, kTaskView, kSwitchType, kSwitchErase, kCorner, kLockKey, kFindMouse, kDockFocus };
    // Win+Tab is taken (and posted as kTaskView) only while this is on.
    static void SetTaskView(bool enabled);
    // Whether Win+number opens the dock's apps (DockNumberKeys); else Windows' own taskbar takes them.
    static void SetDockKeys(bool enabled);
    // Whether Win+T and Win+B put the keyboard on the dock (kDockFocus, lParam 1 for the status area).
    static void SetDockFocus(bool enabled);
    // What resting the pointer in a corner does (top left, top right, bottom left, bottom right; Dock::RunCorner), posted
    // as kCorner; and whether Caps Lock and its like are told (kLockKey, lParam the key).
    static void SetCorners(const int (&actions)[4]);
    static void SetLockKeys(bool enabled);
    // Whether Ctrl pressed twice shows where the pointer is (kFindMouse).
    static void SetFindMouse(bool enabled);
    // Win+Ctrl+<key>, the virtual desktop shortcuts, marked so the hook leaves them alone.
    static bool DesktopChord(WORD key);
    // Which of the Windows key and Win+S open this app's screens; the others reach Windows (NativeStartKey, NativeSearch).
    static void SetStartKeys(bool start, bool search);
    // Whether the dock/topbar is currently in fullscreen mode (so a second Start-key press closes our menu instead of opening Windows Start).
    static void SetFullscreenActive(bool active);
    static bool OverFullscreen();
    // Windows' own screens for the dock buttons, marked so the hook leaves them alone: Start by Ctrl+Esc (past any
    // solo-Win remapping), and Win+<key> (S search, A quick settings, N notification centre).
    static void SystemStart();
    static void SystemChord(WORD key);
    // A key the administrator helper saw while an administrator window had the keyboard (admin::Key bits). Answers
    // admin::Answer bits.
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
    // Plays keys through it without sending or posting anything.
    static bool Check(std::string& report);
    StartKey(const StartKey&) = delete;
    StartKey& operator=(const StartKey&) = delete;

private:
    static LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l);

    static bool TrackHeldKey(bool down, DWORD key, bool modifiers);
    static bool Take(DWORD key, bool down, DWORD scan, bool extended);
    static void HandleTabChord();
    static bool TakeNumber(DWORD key);
    static bool GiveChord(DWORD key, DWORD scan, bool extended, bool modifiers);

    // One key event of a check: the modifiers come with it, not from the keyboard in use.
    struct CheckedPress {
        DWORD key;
        bool down;
        int modifiers;
    };
    // (name, over a fullscreen window, what the helper can do, the keys, the answers expected, what is posted)
    using PlayRemote = std::function<void(const char*, bool, int, std::initializer_list<CheckedPress>, std::initializer_list<int>, const char*)>;
    static void CheckHelperKeys(const PlayRemote& play);
    static void CheckDockKeys(const PlayRemote& play);
    static bool CheckOwnKeys(std::string& sent, std::string& report);
};

}  // namespace otb
