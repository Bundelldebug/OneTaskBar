#include "shell/StartKey.h"

#include <dwmapi.h>
#include <shellapi.h>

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
bool solo = false, searchHeld = false, taskView = false, tabHeld = false;
// WindowSwitchGesture: whether the strip is up, whether Alt has been used for it, and the keys whose release is ours.
bool switching = false, switcher = false, altUsed = false, consumed[256] = {};

bool Down(int key);
// The modifiers the helper reported with its key: this process cannot read them from under an administrator window.
int remote = -1;
void Post(StartKey::Command command, LPARAM value = 0) { PostMessageW(target, notice, command, value); }

bool IsForegroundFullscreen() {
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
    if (key != VK_SHIFT && key != VK_LSHIFT && key != VK_RSHIFT && !altKey) {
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
    if (!switcher || Down(VK_CONTROL) || Down(VK_LWIN) || Down(VK_RWIN)) {
        if (switching) Post(StartKey::kSwitchFinish, 0);
        switching = false;
        return false;
    }
    if (down && key == VK_TAB && (Down(VK_MENU) || switching)) {
        switching = altUsed = consumed[key] = true;
        Post(StartKey::kSwitchCycle, Down(VK_SHIFT));
        return true;
    }
    if (!switching || !down) return false;
    if (key == VK_ESCAPE || key == VK_RETURN) {
        switching = false;
        consumed[key] = true;
        Post(StartKey::kSwitchFinish, key == VK_RETURN);
        return true;
    }
    if (key == VK_LEFT || key == VK_UP || key == VK_RIGHT || key == VK_DOWN || key == VK_HOME || key == VK_END) {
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
}  // namespace

void StartKey::SetSwitcher(bool enabled) { switcher = enabled; }

void StartKey::SwitchEnded() { switching = false; }

int StartKey::Remote(DWORD key, int bits) {
    if (!hook) return 0;
    remote = bits;
    bool down = (bits & admin::kDown) != 0;
    bool swallow = Switch(key, down);
    int sendMask = 0;
    if (!swallow) {
        bool modifiers = Down(VK_SHIFT) || Down(VK_CONTROL) || Down(VK_MENU);
        bool fullscreen = IsForegroundFullscreen();
        if (key == VK_LWIN || key == VK_RWIN) {
            if (!down && held == key) {
                held = 0;
                if (solo && !modifiers && (takeStart || fullscreen)) {
                    sendMask = 4;  // ask elevated helper to send kUnused tap + Win release (avoids UIPI)
                    Post(kStart);
                    swallow = true;
                }
            } else {
                swallow = TrackHeldKey(down, key, modifiers);
            }
        } else if (key == VK_TAB && !down && tabHeld) {
            tabHeld = false;
            swallow = true;
        } else if (key == VK_TAB && down && held && !modifiers && taskView) {
            solo = false;
            if (!tabHeld) {
                tabHeld = true;
                sendMask = 8;  // ask elevated helper to send kUnused tap
                Post(kTaskView);
            }
            swallow = true;
        } else if ((key == 'S' || key == 'Q') && !down && searchHeld) {
            searchHeld = false;
            swallow = true;
        } else if (down) {
            solo = false;
            if ((key == 'S' || key == 'Q') && held && !modifiers && (takeSearch || fullscreen)) {
                if (!searchHeld) {
                    searchHeld = true;
                    sendMask = 8;
                    Post(kSearch);
                }
                swallow = true;
            }
        }
    }
    remote = -1;
    return (swallow ? 1 : 0) | (switching || altUsed ? 2 : 0) | sendMask;
}

void StartKey::SetStartKeys(bool start, bool search) {
    takeStart = start;
    takeSearch = search;
}

void StartKey::SetFullscreenActive(bool active) { fullscreenActive = active; }

void StartKey::SystemStart() {
    INPUT inputs[] = {Key(VK_CONTROL, false), Key(VK_ESCAPE, false), Key(VK_ESCAPE, true), Key(VK_CONTROL, true)};
    SendInput(4, inputs, sizeof(INPUT));
}

void StartKey::SystemChord(WORD key) {
    INPUT inputs[] = {Key(VK_LWIN, false, true), Key(key, false), Key(key, true), Key(VK_LWIN, true, true)};
    SendInput(4, inputs, sizeof(INPUT));
}

void StartKey::SetTaskView(bool enabled) { taskView = enabled; }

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
    switching = altUsed = tabHeld = false;
    for (bool& key : consumed) key = false;
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, &StartKey::Hook, GetModuleHandleW(nullptr), 0);
}

StartKey::~StartKey() {
    if (hook) UnhookWindowsHookEx(hook);
    hook = nullptr;
}

bool StartKey::TrackHeldKey(bool& down, DWORD& key, bool& modifiers) {
    if (down) {
        if (!held) {
            held = key;
            solo = !modifiers;
        } else if (held != key) {
            solo = false;
        }
    } else if (held == key) {
        held = 0;
        if (solo && !modifiers && (takeStart || IsForegroundFullscreen())) {
            INPUT inputs[] = {Key(kUnused, false), Key(kUnused, true), Key(WORD(key), true, true)};
            SendInput(3, inputs, sizeof(INPUT));
            Post(kStart);
            return true;
        }
    }
    return false;
}

void StartKey::HandleTabChord() {
    // Win+Tab opens the app's own desktop overview (C# TaskViewGesture).
    solo = false;
    if (!tabHeld) {
        tabHeld = true;
        INPUT inputs[] = {Key(kUnused, false), Key(kUnused, true)};
        SendInput(2, inputs, sizeof(INPUT));
        Post(kTaskView);
    }
    return;
}

LRESULT CALLBACK StartKey::Hook(int code, WPARAM w, LPARAM l) {
    auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
    if (code != HC_ACTION || data->dwExtraInfo == kOwn) return CallNextHookEx(nullptr, code, w, l);
    bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
    DWORD key = data->vkCode;
    if (key == VK_VOLUME_UP || key == VK_VOLUME_DOWN || key == VK_VOLUME_MUTE) volumeKeyAt = GetTickCount64();
    if (!(data->flags & LLKHF_INJECTED) && Switch(key, down)) return 1;
    bool modifiers = Down(VK_SHIFT) || Down(VK_CONTROL) || Down(VK_MENU);
    if (key == VK_LWIN || key == VK_RWIN) {
        if (TrackHeldKey(down, key, modifiers)) return 1;
    } else if (key == VK_TAB && !down && tabHeld) {
        tabHeld = false;
        return 1;
    } else if (key == VK_TAB && down && held && !modifiers && taskView) {
        HandleTabChord();
        return 1;
    } else if ((key == 'S' || key == 'Q') && !down && searchHeld) {
        searchHeld = false;
        return 1;
    } else if (down) {
        solo = false;
        // Plain Win+S or Win+Q opens One TaskBar search (always in fullscreen; Win+Shift+S stays screen capture).
        if ((key == 'S' || key == 'Q') && held && !modifiers && (takeSearch || IsForegroundFullscreen())) {
            if (!searchHeld) {
                searchHeld = true;
                INPUT inputs[] = {Key(kUnused, false), Key(kUnused, true)};
                SendInput(2, inputs, sizeof(INPUT));
                Post(kSearch);
            }
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
