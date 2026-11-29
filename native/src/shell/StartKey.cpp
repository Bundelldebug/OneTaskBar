#include "shell/StartKey.h"

namespace otb {

namespace {
constexpr ULONG_PTR kOwn = 0x4F54424B;  // marks the keys sent from here
constexpr WORD kUnused = 0xE8;
HHOOK hook = nullptr;
HWND target = nullptr;
UINT notice = 0;
DWORD held = 0;
bool solo = false, searchHeld = false;

bool Down(int key) { return GetAsyncKeyState(key) < 0; }

INPUT Key(WORD key, bool up, bool extended = false) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    input.ki.dwExtraInfo = kOwn;
    return input;
}
}  // namespace

StartKey::StartKey(HWND window, UINT message) {
    target = window;
    notice = message;
    held = 0;
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, &StartKey::Hook, GetModuleHandleW(nullptr), 0);
}

StartKey::~StartKey() {
    if (hook) UnhookWindowsHookEx(hook);
    hook = nullptr;
}

LRESULT CALLBACK StartKey::Hook(int code, WPARAM w, LPARAM l) {
    auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
    if (code != HC_ACTION || data->dwExtraInfo == kOwn) return CallNextHookEx(nullptr, code, w, l);
    bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
    DWORD key = data->vkCode;
    bool modifiers = Down(VK_SHIFT) || Down(VK_CONTROL) || Down(VK_MENU);
    if (key == VK_LWIN || key == VK_RWIN) {
        if (down) {
            if (!held) {
                held = key;
                solo = !modifiers;
            } else if (held != key) {
                solo = false;
            }
        } else if (held == key) {
            held = 0;
            if (solo && !modifiers) {
                INPUT inputs[] = {Key(kUnused, false), Key(kUnused, true), Key(WORD(key), true, true)};
                SendInput(3, inputs, sizeof(INPUT));
                PostMessageW(target, notice, 0, 0);
                return 1;
            }
        }
    } else if (key == 'S' && !down && searchHeld) {
        searchHeld = false;
        return 1;
    } else if (down) {
        solo = false;
        // Only a plain Win+S: Win+Shift+S (the screen capture) belongs to Windows.
        if (key == 'S' && held && !modifiers) {
            if (!searchHeld) {
                searchHeld = true;
                INPUT inputs[] = {Key(kUnused, false), Key(kUnused, true)};
                SendInput(2, inputs, sizeof(INPUT));
                PostMessageW(target, notice, 1, 0);
            }
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
