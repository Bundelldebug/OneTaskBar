#include "shell/Recovery.h"
#include "shell/Takeover.h"

#include <shellapi.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"

namespace otb {

namespace {

// The C# TaskbarMask's window properties.
constexpr wchar_t kState[] = L"OneTaskBar.TaskbarMask.v1", kColor[] = L"OneTaskBar.TaskbarMaskColor.v1";
constexpr LONG_PTR kMarker = 1 << 16, kWasLayered = 1 << 17, kWasTransparent = 1 << 18;

std::wstring StateFile() { return DataFolder() + L"\\taskbar-state.txt"; }

std::vector<HWND> Taskbars() {
    std::vector<HWND> found;
    if (HWND main = FindWindowW(L"Shell_TrayWnd", nullptr)) found.push_back(main);
    for (HWND next = nullptr; (next = FindWindowExW(nullptr, next, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;) found.push_back(next);
    return found;
}

bool Masked(HWND window) {
    COLORREF color;
    BYTE alpha = 255;
    DWORD flags = 0;
    return (reinterpret_cast<LONG_PTR>(GetPropW(window, kState)) & kMarker) && (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) &&
           GetLayeredWindowAttributes(window, &color, &alpha, &flags) && alpha == 0 && (flags & LWA_ALPHA);
}

void Unmask(HWND window) {
    LONG_PTR saved = reinterpret_cast<LONG_PTR>(GetPropW(window, kState));
    if (!(saved & kMarker)) return;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_LAYERED | WS_EX_TRANSPARENT);
    if (saved & kWasLayered) style |= WS_EX_LAYERED;
    if (saved & kWasTransparent) style |= WS_EX_TRANSPARENT;
    SetWindowLongPtrW(window, GWL_EXSTYLE, style);
    if (saved & kWasLayered)
        SetLayeredWindowAttributes(window, COLORREF(reinterpret_cast<LONG_PTR>(GetPropW(window, kColor))), BYTE(saved & 255), DWORD((saved >> 8) & 3));
    RemovePropW(window, kState);
    RemovePropW(window, kColor);
}

void Mask(HWND window) {
    if (Masked(window)) return;
    LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (!GetPropW(window, kState)) {
        COLORREF color = 0;
        BYTE alpha = 255;
        DWORD flags = LWA_ALPHA;
        if ((style & WS_EX_LAYERED) && !GetLayeredWindowAttributes(window, &color, &alpha, &flags)) return;
        LONG_PTR saved = kMarker | ((style & WS_EX_LAYERED) ? kWasLayered : 0) | ((style & WS_EX_TRANSPARENT) ? kWasTransparent : 0) |
                         (LONG_PTR(flags) << 8) | alpha;
        if (!SetPropW(window, kColor, reinterpret_cast<HANDLE>(LONG_PTR(color))) || !SetPropW(window, kState, reinterpret_cast<HANDLE>(saved))) return;
    }
    SetWindowLongPtrW(window, GWL_EXSTYLE, style | WS_EX_LAYERED | WS_EX_TRANSPARENT);
    if (!SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA)) Unmask(window);
}

UINT BarState() {
    APPBARDATA data{sizeof(data)};
    return UINT(SHAppBarMessage(ABM_GETSTATE, &data));
}

void SetBarState(UINT state) {
    APPBARDATA data{sizeof(data)};
    data.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    data.lParam = LPARAM(state);
    if (data.hWnd) SHAppBarMessage(ABM_SETSTATE, &data);
}

// The saved state, or -1.
int Saved() {
    HANDLE file = CreateFileW(StateFile().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return -1;
    char text[16]{};
    DWORD read = 0;
    ReadFile(file, text, sizeof(text) - 1, &read, nullptr);
    CloseHandle(file);
    return read && text[0] >= '0' && text[0] <= '9' ? text[0] - '0' : -1;
}

bool Save(UINT state) {
    HANDLE file = CreateFileW(StateFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char text = char('0' + (state & 3));
    DWORD written = 0;
    bool done = WriteFile(file, &text, 1, &written, nullptr) && written == 1;
    CloseHandle(file);
    return done;
}

// One change of the taskbar at a time: the keeping goes on on a worker, the rest comes from the UI thread and the tray's.
SRWLOCK turn = SRWLOCK_INIT;
struct Turn {
    Turn() { AcquireSRWLockExclusive(&turn); }
    ~Turn() { ReleaseSRWLockExclusive(&turn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};

bool revealed = false;
std::atomic<bool> heldOut{false};  // set by the tray's worker

// Within a turn. A taskbar given back meanwhile has no saved state and is left alone.
void Keep() {
    if (revealed || Saved() < 0) return;
    if (!heldOut && !(BarState() & ABS_AUTOHIDE)) SetBarState(UINT(Saved()) | ABS_AUTOHIDE);
    for (HWND window : Taskbars()) Mask(window);
}

}  // namespace

void takeover::Take() {
    const Turn mine;
    // Without a record of how it was, the taskbar is left alone.
    if (Saved() < 0) {
        UINT state = BarState();
        // a taskbar still carrying our mask was left by an instance that ended without restoring it, so its
        // auto-hide is ours, not the user's: recording it would turn auto-hide on for good.
        bool leftOver = false;
        for (HWND window : Taskbars())
            if (reinterpret_cast<LONG_PTR>(GetPropW(window, kState)) & kMarker) leftOver = true;
        if (leftOver) state &= ~UINT(ABS_AUTOHIDE);
        bool saved = false;
        for (int attempt = 0; attempt < 3 && !(saved = Save(state)); ++attempt) Sleep(50);
        if (!saved) return;
    }
    revealed = false;
    Keep();
    Log("takeover", "taken, was " + std::to_string(Saved()));
}

void takeover::Maintain() {
    // Explorer answers these, and a busy one takes its time.
    background::Run("Takeover.Maintain", [] {
        const Turn mine;
        Keep();
    });
}

void takeover::StartKeeping() {
    background::Run("Takeover.Keep", [] {
        while (background::Pause(1500)) {
            const Turn mine;
            Keep();
        }
    });
}

void takeover::MaskWindow(HWND window) {
    if (Saved() >= 0) Mask(window);
}

void takeover::UnmaskWindow(HWND window) { Unmask(window); }

void takeover::Hide(HWND window) { Mask(window); }

void takeover::Restore() {
    const Turn mine;
    // The overflow may have been left transparent by a tray panel.
    for (const wchar_t* name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"})
        if (HWND overflow = FindWindowW(name, nullptr)) Unmask(overflow);
    int saved = Saved();
    for (HWND window : Taskbars()) Unmask(window);
    if (saved >= 0) {
        SetBarState(UINT(saved));
        DeleteFileW(StateFile().c_str());
        Log("takeover", "restored to " + std::to_string(saved));
    }
    revealed = false;
}

bool takeover::AutoHide() {
    int saved = Saved();
    return saved >= 0 && (saved & ABS_AUTOHIDE);
}

void takeover::SetAutoHide(bool value) {
    const Turn mine;
    int saved = Saved();
    if (saved < 0) return;
    Save(value ? UINT(saved) | ABS_AUTOHIDE : UINT(saved) & ~UINT(ABS_AUTOHIDE));
    Keep();
}

void takeover::Reveal(bool show) {
    const Turn mine;
    if (Saved() < 0) return;
    revealed = show;
    if (!show) {
        Keep();
        return;
    }
    // Leave auto-hide intact during fallback so maximized windows keep their bounds.
    for (HWND window : Taskbars()) Unmask(window);
}

void takeover::HoldOut(bool on) {
    const Turn mine;
    static UINT before = 0;
    static bool taken = false;
    if (on) {
        before = BarState();
        taken = Saved() >= 0;
        if (!(before & ABS_AUTOHIDE)) return;
        heldOut = true;
        SetBarState(before & ~UINT(ABS_AUTOHIDE));
        return;
    }
    if (!heldOut.exchange(false)) return;
    // Taken over: as Maintain keeps it, or left alone when the app has given the taskbar back meanwhile.
    if (!taken) SetBarState(before);
    else if (Saved() >= 0) SetBarState(UINT(Saved()) | ABS_AUTOHIDE);
}

bool takeover::InUse() {
    auto belongs = [](HWND window) {
        for (HWND at = window; at; at = GetParent(at)) {
            wchar_t name[96] = L"";
            GetClassNameW(at, name, 96);
            for (const wchar_t* mine : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow",
                                        L"#32768", L"Xaml_WindowedPopupClass"})
                if (wcscmp(name, mine) == 0) return true;
        }
        return false;
    };
    POINT at;
    GetCursorPos(&at);
    HWND under = WindowFromPoint(at);
    return belongs(under) || belongs(GetForegroundWindow());
}

namespace {

DWORD guardThread = 0;
bool chordHeld = false;

// Ctrl+Shift+Tab+1 (the C# guard's emergency exit): ends the app even when it no longer answers.
LRESULT CALLBACK EmergencyHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        DWORD key = reinterpret_cast<KBDLLHOOKSTRUCT*>(l)->vkCode;
        if (w != WM_KEYDOWN && w != WM_SYSKEYDOWN) {
            chordHeld = false;
        } else {
            auto held = [key](int wanted) { return key == DWORD(wanted) || GetAsyncKeyState(wanted) < 0; };
            bool control = held(VK_CONTROL) || key == VK_LCONTROL || key == VK_RCONTROL;
            bool shift = held(VK_SHIFT) || key == VK_LSHIFT || key == VK_RSHIFT;
            if (control && shift && held(VK_TAB) && (held('1') || held(VK_NUMPAD1)) && !chordHeld) {
                chordHeld = true;
                PostThreadMessageW(guardThread, WM_APP + 1, 0, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

// Sleeps until the watched app ends; input wakes it only for the hook.
void WaitOrEmergency(HANDLE watched) {
    MSG message;
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    guardThread = GetCurrentThreadId();
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, EmergencyHook, GetModuleHandleW(nullptr), 0);
    HWND fixture = nullptr;
    if (GetEnvironmentVariableW(L"ONETASKBAR_GUARD_PROBE", nullptr, 0) &&
        GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        WNDCLASSW type{};
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"OneTaskBar.Native.GuardFixture";
        RegisterClassW(&type);
        fixture = CreateWindowExW(0, type.lpszClassName, L"isolated guard check", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, type.hInstance, nullptr);
        Log("guard-probe", fixture ? "control ready" : "control failed " + std::to_string(GetLastError()));
    }
    for (bool done = false; !done;) {
        DWORD woke = MsgWaitForMultipleObjectsEx(1, &watched, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (woke != WAIT_OBJECT_0 + 1) break;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_APP + 1 && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["EmergencyExit"].Bool(true)) {
                TerminateProcess(watched, 0);
                WaitForSingleObject(watched, 3000);
                done = true;
                break;
            }
            DispatchMessageW(&message);
        }
    }
    if (hook) UnhookWindowsHookEx(hook);
    if (fixture) DestroyWindow(fixture);
}

}  // namespace

void takeover::StartGuard() {
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(self) + L"\" --guard " + std::to_wstring(GetCurrentProcessId());
    if (wcsstr(GetCommandLineW(), L"--unpackaged")) command += L" --unpackaged";
    STARTUPINFOW start{sizeof(start)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(self, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &process)) {
        Log("guard", "started " + std::to_string(process.dwProcessId));
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else
        Log("guard", "start failed " + std::to_string(GetLastError()));
}

int takeover::Guard(DWORD process) {
    Log("guard", "watching " + std::to_string(process));
    HANDLE watched = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!watched) watched = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    DWORD ended = 0;
    if (watched) {
        WaitOrEmergency(watched);
        GetExitCodeProcess(watched, &ended);
        CloseHandle(watched);
    } else
        Log("guard", "cannot watch " + std::to_string(GetLastError()));
    // A clean exit has restored already; a newly started copy has taken over again and keeps it.
    HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\OneTaskBar.Native");
    if (running) {
        CloseHandle(running);
        return 0;
    }
    // Closing gives the taskbar back first: a crash after that is not worth a new start.
    const bool again = Saved() >= 0 && recovery::Crashed(ended);
    if (ended) Log("guard", "the app ended with " + std::to_string(ended) + (again ? ", starting it again" : ""));
    Restore();
    return again ? recovery::kRestart : 0;
}

}  // namespace otb
