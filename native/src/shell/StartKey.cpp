#include "shell/StartKey.h"

#include <dwmapi.h>
#include <shellapi.h>

#include <initializer_list>
#include <string>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/AdminSupport.h"

namespace otb {

namespace {
constexpr ULONG_PTR kOwn = 0x4F54424B;  // marks the keys sent from here
constexpr WORD kUnused = 0xE8;
HHOOK hook = nullptr;
HWND target = nullptr;
UINT notice = 0;
DWORD held = 0;
ULONGLONG volumeKeyAt = 0;
bool takeStart = true, takeSearch = true, fullscreenActive = false;
bool solo = false, searchHeld = false, taskView = false, tabHeld = false, dockKeys = false, dockFocus = false;
DWORD digitHeld = 0;
bool lockKeys = false, findMouse = false;
int corners[4] = {};
// WindowSwitchGesture: whether the strip is up, whether Alt has been used for it, and the keys whose release is ours.
bool switching = false, switcher = false, altUsed = false, consumed[256] = {};

bool Down(int key);
void Mask();
// Over a fullscreen window the Windows key is kept from Windows until another key makes it a shortcut: with it down, a
// game's mouse click would be Windows' own Win+click (Click to Do).
bool withheld = false;
ULONGLONG heldAt = 0;  // when the Windows key last reported itself down (it repeats while it is held)
// What the helper is asked to send (admin::Answer bits). Windows drops anything this process sends while an
// administrator window is in front, so only the helper can.
int asked = 0;
// StartKey::Check: nothing is sent or posted, only written down.
std::string* probe = nullptr;
bool probeFull = false;

// The modifiers the helper reported with its key: this process cannot read them from under an administrator window.
int remote = -1;
void Post(StartKey::Command command, LPARAM value = 0) {
    if (probe) *probe += command == StartKey::kStart ? "start " : command == StartKey::kSearch ? "search " : command == StartKey::kDockApp ? "app" + std::to_string(value) + " " : command == StartKey::kDockFocus ? value ? "status " : "dock " : "post ";
    else PostMessageW(target, notice, command, value);
}

bool IsForegroundFullscreen() {
    if (probe) return probeFull;
    QUERY_USER_NOTIFICATION_STATE qns{};
    if (SHQueryUserNotificationState(&qns) == S_OK && qns == QUNS_RUNNING_D3D_FULL_SCREEN) return true;
    HWND front = GetForegroundWindow();
    if (!front) return fullscreenActive;
    if (HWND root = GetAncestor(front, GA_ROOT)) front = root;
    if (!IsWindowVisible(front) || IsIconic(front)) return fullscreenActive;
    DWORD pid = 0;
    GetWindowThreadProcessId(front, &pid);
    if (pid == GetCurrentProcessId()) return fullscreenActive;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(front, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    wchar_t cls[64]{};
    GetClassNameW(front, cls, ARRAYSIZE(cls));
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return false;
    }
    HMONITOR mon = MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    const auto covers = [&](const RECT& r) {
        return !IsRectEmpty(&r) && r.left <= mi.rcMonitor.left + 1 && r.top <= mi.rcMonitor.top + 1 &&
               r.right >= mi.rcMonitor.right - 1 && r.bottom >= mi.rcMonitor.bottom - 1;
    };
    RECT client{}, frame{};
    if (!GetClientRect(front, &client)) return false;
    POINT tl{client.left, client.top}, br{client.right, client.bottom};
    if (!ClientToScreen(front, &tl) || !ClientToScreen(front, &br)) return false;
    if (!covers({tl.x, tl.y, br.x, br.y})) return false;
    if (FAILED(DwmGetWindowAttribute(front, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) &&
        !GetWindowRect(front, &frame)) {
        return false;
    }
    return covers(frame);
}

static bool PostSwitchKey(DWORD& key, bool& altKey) {
    // Typing while Alt is held narrows the cards by name (Oriel's Alt+Tab): the key is ours, not the window's menu.
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || key == VK_SPACE) {
        consumed[key] = true;
        Post(StartKey::kSwitchType, LPARAM(key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key == VK_SPACE ? ' ' : key));
        return true;
    }
    if (key == VK_BACK) {
        consumed[key] = true;
        Post(StartKey::kSwitchErase);
        return true;
    }
    if (key != VK_SHIFT && key != VK_LSHIFT && key != VK_RSHIFT && key != VK_LWIN && key != VK_RWIN && !altKey) {
        switching = false;
        Post(StartKey::kSwitchFinish, 0);
    }
    return false;
}

// Returns true when the key is the switcher's and must not reach Windows.
bool Switch(DWORD key, bool down) {
    if (key >= 256) return false;
    if (!down && consumed[key]) {
        consumed[key] = false;
        return true;
    }
    bool altKey = key == VK_MENU || key == VK_LMENU || key == VK_RMENU;
    if (!down && altKey && altUsed) {
        altUsed = false;
        if (switching) Post(StartKey::kSwitchFinish, 1);
        switching = false;
        return false;
    }
    if (!switcher || Down(VK_CONTROL)) {
        if (switching) Post(StartKey::kSwitchFinish, 0);
        switching = false;
        return false;
    }
    const bool winDown = Down(VK_LWIN) || Down(VK_RWIN);
    if (down && key == VK_TAB && (Down(VK_MENU) || switching)) {
        switching = altUsed = consumed[key] = true;
        if (winDown) {
            solo = false;
            Mask();
        }
        Post(StartKey::kSwitchCycle, (Down(VK_SHIFT) ? 1 : 0) | (winDown ? 2 : 0));
        return true;
    }
    if (winDown && !switching) return false;
    if (!switching || !down) return false;
    if (key == VK_ESCAPE || key == VK_RETURN) {
        switching = false;
        consumed[key] = true;
        Post(StartKey::kSwitchFinish, key == VK_RETURN);
        return true;
    }
    if (key == VK_LEFT || key == VK_UP || key == VK_RIGHT || key == VK_DOWN || key == VK_HOME || key == VK_END || key == VK_DELETE) {
        consumed[key] = true;
        Post(StartKey::kSwitchNavigate, LPARAM(key));
        return true;
    }
    return PostSwitchKey(key, altKey);
}

bool Down(int key) {
    if (remote < 0) return GetAsyncKeyState(key) < 0;
    if (key == VK_MENU) return remote & admin::kAlt;
    if (key == VK_SHIFT) return remote & admin::kShift;
    if (key == VK_CONTROL) return remote & admin::kControl;
    return (key == VK_LWIN || key == VK_RWIN) && (remote & admin::kWin);
}

INPUT Key(WORD key, bool up, bool extended = false) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    input.ki.dwExtraInfo = kOwn;
    return input;
}

void Send(std::initializer_list<INPUT> inputs) {
    if (!probe) {
        SendInput(UINT(inputs.size()), const_cast<INPUT*>(inputs.begin()), sizeof(INPUT));
        return;
    }
    for (const INPUT& input : inputs) *probe += std::to_string(input.ki.wVk) + (input.ki.dwFlags & KEYEVENTF_KEYUP ? "^ " : "v ");
}

// An unused key, so that Windows does not take the Windows key for one pressed alone.
void Mask() {
    if (remote >= 0) asked |= admin::kSendMask;
    else Send({Key(kUnused, false), Key(kUnused, true)});
}
}  // namespace

void StartKey::SetSwitcher(bool enabled) { switcher = enabled; }

void StartKey::SwitchEnded() { switching = false; }

int StartKey::Remote(DWORD key, int bits) {
    if (!hook && !probe) return 0;
    remote = bits;
    asked = 0;
    bool down = (bits & admin::kDown) != 0;
    bool swallow = Switch(key, down) || Take(key, down, 0, false);
    remote = -1;
    if (!probe && !down && (key == VK_LWIN || key == VK_RWIN))
        Log("start-key", std::string("over an administrator window: ") + (swallow ? "One TaskBar Start" : bits & admin::kCanSend ? "left to Windows" : "left to Windows (earlier helper)"));
    return (swallow ? admin::kSwallow : 0) | (switching || altUsed ? admin::kSwitcherUp : 0) | (withheld ? admin::kWithheld : 0) | asked;
}

void StartKey::SetStartKeys(bool start, bool search) {
    takeStart = start;
    takeSearch = search;
}

bool StartKey::OverFullscreen() { return IsForegroundFullscreen(); }

void StartKey::SetFullscreenActive(bool active) { fullscreenActive = active; }

void StartKey::SystemStart() {
    INPUT inputs[] = {Key(VK_CONTROL, false), Key(VK_ESCAPE, false), Key(VK_ESCAPE, true), Key(VK_CONTROL, true)};
    SendInput(4, inputs, sizeof(INPUT));
}

void StartKey::SystemChord(WORD key) {
    INPUT inputs[] = {Key(VK_LWIN, false, true), Key(key, false), Key(key, true), Key(VK_LWIN, true, true)};
    SendInput(4, inputs, sizeof(INPUT));
}

void StartKey::SetCorners(const int (&actions)[4]) {
    std::copy(std::begin(actions), std::end(actions), std::begin(corners));
    otb_corners_set(target, notice, kCorner, corners);
}

void StartKey::SetLockKeys(bool enabled) { lockKeys = enabled; }

void StartKey::SetFindMouse(bool enabled) { findMouse = enabled; }

void StartKey::SetTaskView(bool enabled) { taskView = enabled; }

void StartKey::SetDockKeys(bool enabled) { dockKeys = enabled; }
void StartKey::SetDockFocus(bool enabled) { dockFocus = enabled; }

bool StartKey::DesktopChord(WORD key) {
    bool arrow = key == VK_LEFT || key == VK_RIGHT;
    INPUT inputs[] = {Key(VK_LWIN, false, true), Key(VK_CONTROL, false), Key(key, false, arrow), Key(key, true, arrow), Key(VK_CONTROL, true), Key(VK_LWIN, true, true)};
    return SendInput(6, inputs, sizeof(INPUT)) == 6;
}

ULONGLONG StartKey::VolumeKeyAt() { return volumeKeyAt; }

StartKey::StartKey(HWND window, UINT message) {
    target = window;
    notice = message;
    held = 0;
    switching = altUsed = tabHeld = withheld = false;
    for (bool& key : consumed) key = false;
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, &StartKey::Hook, GetModuleHandleW(nullptr), 0);
    otb_corners_set(target, notice, kCorner, corners);
}

StartKey::~StartKey() {
    otb_corners_set(nullptr, 0, 0, nullptr);
    if (hook) UnhookWindowsHookEx(hook);
    hook = nullptr;
}

bool StartKey::TrackHeldKey(bool down, DWORD key, bool modifiers) {
    // A helper of an earlier version cannot send keys: nothing may be kept from Windows on its word.
    const bool sends = remote < 0 || (remote & admin::kCanSend);
    if (down) {
        heldAt = GetTickCount64();
        if (!held) {
            held = key;
            solo = !modifiers;
            withheld = solo && sends && IsForegroundFullscreen();
        } else if (held != key) {
            solo = false;
        }
        return withheld;
    }
    if (held != key) return false;
    held = 0;
    const bool alone = solo && !modifiers;
    if (withheld) {
        // Windows never saw it go down.
        withheld = false;
        if (alone) {
            Mask();
            Post(kStart);
        }
        return true;
    }
    if (!alone || !sends || !(takeStart || IsForegroundFullscreen())) return false;
    if (remote >= 0) asked |= admin::kSendWinUp;
    else Send({Key(kUnused, false), Key(kUnused, true), Key(WORD(key), true, true)});
    Post(kStart);
    return true;
}

void StartKey::HandleTabChord() {
    // Win+Tab opens the app's own desktop overview (C# TaskViewGesture).
    solo = false;
    if (!tabHeld) {
        tabHeld = true;
        Mask();
        Post(kTaskView);
    }
}

// Every key but the switcher's; true when it must not reach Windows.
// A shortcut after all (Win+G, Win+Shift+S): the Windows key kept back goes down first, then this key again.
bool StartKey::GiveChord(DWORD key, DWORD scan, bool extended, bool modifiers) {
    withheld = false;
    if (key == 'L' && !modifiers) {
        // Windows takes this one only from the keyboard itself.
        held = 0;
        if (probe) *probe += "lock ";
        else LockWorkStation();
        return true;
    }
    if (remote >= 0) {
        asked |= admin::kSendChord;
    } else {
        INPUT again = Key(WORD(key), false, extended);
        again.ki.wScan = WORD(scan);
        Send({Key(WORD(held), false, true), again});
    }
    return true;
}

// Win+1 to Win+0, and with Shift one more window; with Ctrl or Alt they stay Windows'.
bool StartKey::TakeNumber(DWORD key) {
    if (dockFocus && held && (key == 'T' || key == 'B') && !Down(VK_CONTROL) && !Down(VK_MENU) && !Down(VK_SHIFT)) {
        heldAt = GetTickCount64();
        if (digitHeld != key) {
            digitHeld = key;
            Mask();
            Post(kDockFocus, key == 'B');
        }
        return true;
    }
    if (!dockKeys || !held || key < '0' || key > '9' || Down(VK_CONTROL) || Down(VK_MENU)) return false;
    heldAt = GetTickCount64();
    if (digitHeld != key) {
        digitHeld = key;
        Mask();
        Post(kDockApp, LPARAM((key == '0' ? 9 : key - '1') | (Down(VK_SHIFT) ? 0x100 : 0)));
    }
    return true;
}

bool StartKey::Take(DWORD key, bool down, DWORD scan, bool extended) {
    const bool modifiers = Down(VK_SHIFT) || Down(VK_CONTROL) || Down(VK_MENU);
    if (key == VK_LWIN || key == VK_RWIN) return TrackHeldKey(down, key, modifiers);
    // A release that never came (the lock screen, another program's hook) must not turn the keys after it into shortcuts.
    if (held && (withheld ? GetTickCount64() - heldAt > 1500 : !Down(VK_LWIN) && !Down(VK_RWIN))) {
        held = 0;
        solo = withheld = false;
    }
    if (key == VK_TAB && !down && tabHeld) {
        tabHeld = false;
        return true;
    }
    if (key == VK_TAB && down && held && !modifiers && taskView) {
        heldAt = GetTickCount64();
        HandleTabChord();
        return true;
    }
    if ((key == 'S' || key == 'Q') && !down && searchHeld) {
        searchHeld = false;
        return true;
    }
    // Pressed again without the Windows key: its release was lost, and this press is the window's.
    if (key == digitHeld && down && !held) digitHeld = 0;
    if (key == digitHeld && !down) {
        digitHeld = 0;
        return true;
    }
    if (!down) return false;
    solo = false;
    if (TakeNumber(key)) return true;
    // Plain Win+S or Win+Q opens One TaskBar search (always in fullscreen; Win+Shift+S stays screen capture).
    if ((key == 'S' || key == 'Q') && held && !modifiers && (takeSearch || IsForegroundFullscreen())) {
        heldAt = GetTickCount64();  // S repeats now instead of the Windows key
        if (!searchHeld) {
            searchHeld = true;
            Mask();
            Post(kSearch);
        }
        return true;
    }
    if (!withheld) return false;
    return GiveChord(key, scan, extended, modifiers);
}

LRESULT CALLBACK StartKey::Hook(int code, WPARAM w, LPARAM l) {
    auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
    if (code != HC_ACTION || data->dwExtraInfo == kOwn) return CallNextHookEx(nullptr, code, w, l);
    bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
    DWORD key = data->vkCode;
    if (key == VK_VOLUME_UP || key == VK_VOLUME_DOWN || key == VK_VOLUME_MUTE) volumeKeyAt = GetTickCount64();
    if (findMouse && otb_find_mouse_key(key, down, GetTickCount64())) Post(kFindMouse);
    if (lockKeys && !down && (key == VK_CAPITAL || key == VK_NUMLOCK || key == VK_SCROLL)) Post(kLockKey, LPARAM(key));
    if (!(data->flags & LLKHF_INJECTED) && Switch(key, down)) return 1;
    if (Take(key, down, data->scanCode, (data->flags & LLKHF_EXTENDED) != 0)) return 1;
    return CallNextHookEx(nullptr, code, w, l);
}

// One key at a time from the helper's side (no key of this PC is read): what is sent and what is answered.
void StartKey::CheckHelperKeys(const PlayRemote& play) {
    using namespace admin;
    constexpr int keep = kSwallow | kWithheld;
    play("fullscreen Win alone never reaches Windows", true, kCanSend, {{VK_LWIN, true, 0}, {VK_LWIN, true, kWin}, {VK_LWIN, false, kWin}},
         {keep, keep, kSwallow | kSendMask}, "start ");
    play("fullscreen Win+G is handed to Windows whole", true, kCanSend, {{VK_LWIN, true, 0}, {'G', true, kWin}, {'G', false, kWin}, {VK_LWIN, false, kWin}},
         {keep, kSwallow | kSendChord, 0, 0}, "");
    play("fullscreen Win+Shift+S stays the screen capture", true, kCanSend,
         {{VK_LWIN, true, 0}, {VK_LSHIFT, true, kWin}, {'S', true, kWin | kShift}, {'S', false, kWin | kShift}, {VK_LSHIFT, false, kWin}, {VK_LWIN, false, kWin}},
         {keep, kSwallow | kSendChord, 0, 0, 0, 0}, "");
    play("fullscreen Win+S opens the search only", true, kCanSend, {{VK_LWIN, true, 0}, {'S', true, kWin}, {'S', false, kWin}, {VK_LWIN, false, kWin}},
         {keep, keep | kSendMask, keep, kSwallow}, "search ");
    play("an earlier helper always lets the release through", true, 0, {{VK_LWIN, true, 0}, {VK_LWIN, false, kWin}}, {0, 0}, "");
    play("a window that is not fullscreen keeps Windows' own key", false, kCanSend, {{VK_LWIN, true, 0}, {VK_LWIN, false, kWin}}, {0, 0}, "");
    for (int abilities : {0, int(kCanSend)})
        play(abilities ? "WASD after Win are plain keys" : "WASD after Win are plain keys with an earlier helper", true, abilities,
             {{VK_LWIN, true, 0}, {VK_LWIN, false, kWin}, {'W', true, 0}, {'W', false, 0}, {'A', true, 0}, {'A', false, 0},
              {'S', true, 0}, {'S', false, 0}, {'D', true, 0}, {'D', false, 0}},
             {abilities ? keep : 0, abilities ? kSwallow | kSendMask : 0, 0, 0, 0, 0, 0, 0, 0, 0}, abilities ? "start " : "");
    play("a lost Win release does not turn S into the search", true, 0, {{VK_LWIN, true, 0}, {'S', true, 0}, {'S', false, 0}}, {0, 0, 0}, "");
    takeStart = true;
    play("over a windowed administrator app the helper sends the release", false, kCanSend, {{VK_LWIN, true, 0}, {VK_LWIN, false, kWin}},
         {0, kSwallow | kSendWinUp}, "start ");
}

// Win+number: the dock's apps.
void StartKey::CheckDockKeys(const PlayRemote& play) {
    using namespace admin;
    constexpr int keep = kSwallow | kWithheld;
    play("Win+1 is left to Windows while it is off", false, kCanSend, {{VK_LWIN, true, 0}, {'1', true, kWin}, {'1', false, kWin}, {VK_LWIN, false, kWin}}, {0, 0, 0, 0}, "");
    dockKeys = true;
    play("Win+1 opens the first app once, however long it is held", false, kCanSend,
         {{VK_LWIN, true, 0}, {'1', true, kWin}, {'1', true, kWin}, {'1', false, kWin}, {VK_LWIN, false, kWin}},
         {0, kSwallow | kSendMask, kSwallow, kSwallow, 0}, "app0 ");
    play("Win+T is left to Windows while it is off", false, kCanSend, {{VK_LWIN, true, 0}, {'T', true, kWin}, {'T', false, kWin}, {VK_LWIN, false, kWin}}, {0, 0, 0, 0}, "");
    dockFocus = true;
    play("Win+T puts the keyboard on the apps", false, kCanSend, {{VK_LWIN, true, 0}, {'T', true, kWin}, {'T', false, kWin}, {VK_LWIN, false, kWin}},
         {0, kSwallow | kSendMask, kSwallow, 0}, "dock ");
    play("Win+B puts it on the status area", false, kCanSend, {{VK_LWIN, true, 0}, {'B', true, kWin}, {'B', false, kWin}, {VK_LWIN, false, kWin}},
         {0, kSwallow | kSendMask, kSwallow, 0}, "status ");
    play("Win+Shift+T stays Windows'", false, kCanSend, {{VK_LWIN, true, 0}, {'T', true, kWin | kShift}, {'T', false, kWin | kShift}, {VK_LWIN, false, kWin}}, {0, 0, 0, 0}, "");
    dockFocus = false;
    play("Win+Shift+0 opens another window of the tenth", false, kCanSend,
         {{VK_LWIN, true, 0}, {VK_LSHIFT, true, kWin}, {'0', true, kWin | kShift}, {'0', false, kWin | kShift}, {VK_LSHIFT, false, kWin}, {VK_LWIN, false, kWin}},
         {0, 0, kSwallow | kSendMask, kSwallow, 0, 0}, "app265 ");
    play("Win+Ctrl+1 stays Windows'", false, kCanSend, {{VK_LWIN, true, 0}, {'1', true, kWin | kControl}, {'1', false, kWin | kControl}, {VK_LWIN, false, kWin}}, {0, 0, 0, 0}, "");
    play("Win+2 over a game opens the app and not Start", true, kCanSend, {{VK_LWIN, true, 0}, {'2', true, kWin}, {'2', false, kWin}, {VK_LWIN, false, kWin}},
         {keep, keep | kSendMask, keep, kSwallow}, "app1 ");
    play("a number alone is typed", false, kCanSend, {{'1', true, 0}, {'1', false, 0}}, {0, 0}, "");
    play("a lost number release does not swallow the next one", false, kCanSend,
         {{VK_LWIN, true, 0}, {'1', true, kWin}, {VK_LWIN, false, kWin}, {'1', true, 0}, {'1', false, 0}}, {0, kSwallow | kSendMask, 0, 0, 0}, "app0 ");
    dockKeys = false;
}

bool StartKey::CheckOwnKeys(std::string& sent, std::string& report) {
    // The hook's own way, without the helper.
    bool passed = true;
    auto own = [&](const char* name, std::initializer_list<CheckedPress> presses, const char* expected) {
        probeFull = true;
        sent.clear();
        bool ok = true;
        for (const CheckedPress& press : presses) {
            // The modifiers come from the press, not from the keyboard in use.
            remote = press.modifiers;
            const bool plain = !Down(VK_SHIFT) && !Down(VK_CONTROL) && !Down(VK_MENU);
            remote = -1;
            if (press.key == VK_LWIN) ok = TrackHeldKey(press.down, press.key, !plain) && ok;
            else Take(press.key, press.down, 0, false);
        }
        ok = ok && sent == expected && !held && !withheld;
        report += std::string(ok ? "PASS " : "FAIL ") + name + "\n";
        passed = passed && ok;
    };
    own("without the helper the key is kept from Windows too", {{VK_LWIN, true, 0}, {VK_LWIN, false, 0}}, "232v 232^ start ");
    return passed;
}

bool StartKey::Check(std::string& report) {
    const bool start = takeStart, search = takeSearch, view = taskView, strip = switcher, digits = dockKeys, full = probeFull;
    std::string sent;
    probe = &sent;
    held = 0;
    solo = withheld = searchHeld = tabHeld = false;
    takeStart = takeSearch = taskView = switcher = dockKeys = false;
    digitHeld = 0;
    bool passed = true;
    const PlayRemote play = [&](const char* name, bool fullscreen, int abilities, std::initializer_list<CheckedPress> presses, std::initializer_list<int> answers,
                    const char* posted) {
        probeFull = fullscreen;
        sent.clear();
        bool ok = true;
        auto answer = answers.begin();
        for (const CheckedPress& press : presses) ok = Remote(press.key, abilities | press.modifiers | (press.down ? admin::kDown : 0)) == *answer++ && ok;
        ok = ok && sent == posted && !held && !withheld;
        report += std::string(ok ? "PASS " : "FAIL ") + name + "\n";
        passed = passed && ok;
    };
    CheckHelperKeys(play);
    takeStart = false;
    CheckDockKeys(play);
    takeStart = true;
    passed = CheckOwnKeys(sent, report) && passed;
    probe = nullptr;
    takeStart = start;
    takeSearch = search;
    taskView = view;
    switcher = strip;
    dockKeys = digits;
    probeFull = full;
    return passed;
}

}  // namespace otb
