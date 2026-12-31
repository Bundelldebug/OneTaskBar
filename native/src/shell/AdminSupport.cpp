#include "shell/AdminSupport.h"

#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <cstdio>
#include <thread>

#include "core/Background.h"
#include "core/Log.h"
#include "shell/AdminTrust.h"
#include "shell/AppControl.h"
#include "shell/LogonTask.h"
#include "shell/OutsideRun.h"
#include "ui/Loc.h"

namespace otb::admin {

namespace {

constexpr wchar_t kTask[] = L"OneTaskBar.Native.Admin";
constexpr wchar_t kHelperClass[] = L"OneTaskBar.Native.AdminHelper";
constexpr UINT kActivate = WM_APP + 1, kMinimize = WM_APP + 2, kQuit = WM_APP + 3, kVersion = WM_APP + 4, kAltHeld = WM_APP + 5, kCloseWindow = WM_APP + 6;
// Raised whenever the helper learns something. Earlier helpers answer 0. 1: keeps the Windows key back, takes the
// foreground, tells of Alt, closes windows. 2: works for this app only (shell/AdminTrust).
// 3: hands over Win+number.
constexpr int kHelperVersion = 3;
constexpr ULONG_PTR kOwn = 0x4F54424B;  // the mark StartKey's own hook leaves alone

std::atomic<int> registered{-1};
ULONGLONG started = 0;
std::atomic<bool> changing{false};

std::wstring HelperFolder() {
    PWSTR folder = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder))) result = std::wstring(folder) + L"\\OneTaskBar Helper";
    CoTaskMemFree(folder);
    return result;
}

bool SelfElevated() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD length = 0;
    bool result = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) &&
                  GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &length) && elevation.TokenIsElevated;
    if (token) CloseHandle(token);
    return result;
}

HWND Helper() { return FindWindowW(kHelperClass, nullptr); }

bool Ask(UINT message, HWND window) {
    HWND helper = Helper();
    if (!helper) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(helper, &process);
    AllowSetForegroundWindow(process);
    return trust::Request(helper, message, window);
}

// ---- the helper process ----

HHOOK hook = nullptr;
std::wstring program;  // the app file this helper was registered for
bool switching = false;
HWND cachedWindow = nullptr;
bool cachedElevated = false;
ULONGLONG cachedAt = 0, appSeen = 0;

bool ForegroundElevated() {
    HWND front = GetForegroundWindow();
    if (!front) return false;
    if (front != cachedWindow || GetTickCount64() - cachedAt > 2000) {
        cachedWindow = front;
        cachedElevated = Elevated(front);
        cachedAt = GetTickCount64();
    }
    return cachedElevated;
}

// The Windows key and what goes with it, sent from here: Windows lets only an administrator's keys into such a window.
DWORD heldWin = 0;  // the Windows key kept from Windows, 0 for none

INPUT OwnKey(DWORD key, bool up, DWORD scan = 0, bool extended = false) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = WORD(key);
    input.ki.wScan = WORD(scan);
    input.ki.dwExtraInfo = kOwn;
    input.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    return input;
}

void SendFor(DWORD_PTR answer, const KBDLLHOOKSTRUCT& data, DWORD win) {
    INPUT inputs[4];
    UINT count = 0;
    if (answer & (kSendMask | kSendWinUp)) {
        inputs[count++] = OwnKey(0xE8, false);
        inputs[count++] = OwnKey(0xE8, true);
    }
    if (answer & kSendChord) {
        inputs[count++] = OwnKey(win ? win : VK_LWIN, false, 0, true);
        inputs[count++] = OwnKey(data.vkCode, false, data.scanCode, (data.flags & LLKHF_EXTENDED) != 0);
    } else if (answer & kSendWinUp) {
        inputs[count++] = OwnKey(data.vkCode, true, 0, true);
    }
    if (count) SendInput(count, inputs, sizeof(INPUT));
}

// Alt+Tab and the Windows key are handed to the app, and only while an administrator window has the keyboard; every
// other key goes to that window untouched. While the app's switcher is up, or the Windows key is kept back, every key
// is sent.
// The app did not answer: what was kept back is given to Windows now, unless it is only being let go.
static bool ReleaseUnanswered(const KBDLLHOOKSTRUCT& data, bool winKey, bool down, DWORD kept) {
    switching = false;
    if (kept) {
        if (winKey && !down) {
            heldWin = 0;
            return true;
        }
        if (winKey) return true;
        if (down) {
            heldWin = 0;
            SendFor(kSendChord, data, kept);
            return true;
        }
    }
    return false;
}

LRESULT CALLBACK Hook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
        bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        bool alt = (data->flags & LLKHF_ALTDOWN) || GetAsyncKeyState(VK_MENU) < 0;
        bool win = heldWin || GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0;
        bool winKey = data->vkCode == VK_LWIN || data->vkCode == VK_RWIN;
        bool winShortcut = winKey || (win && (data->vkCode == 'S' || data->vkCode == 'Q' || data->vkCode == VK_TAB || (data->vkCode >= '0' && data->vkCode <= '9')));
        bool owned = switching || heldWin || (down && data->vkCode == VK_TAB && alt) || winShortcut;
        // A Windows key kept back over an administrator window is seen through even if another window came forward.
        if (owned && !(data->flags & LLKHF_INJECTED) && (heldWin || ForegroundElevated())) {
            LPARAM bits = (down ? kDown : 0) | (alt ? kAlt : 0) | (GetAsyncKeyState(VK_SHIFT) < 0 ? kShift : 0) |
                          (GetAsyncKeyState(VK_CONTROL) < 0 ? kControl : 0) | (win ? kWin : 0) | kCanSend;
            DWORD_PTR answer = 0;
            const DWORD kept = heldWin;
            HWND app = trust::App(program);
            if (app && SendMessageTimeoutW(app, kRemoteKey, data->vkCode, bits, SMTO_ABORTIFHUNG, 80, &answer)) {
                switching = (answer & kSwitcherUp) != 0;
                // An earlier answer came too late and Windows was told of the Windows key after all: it has to hear of its
                // release too, or the key stays down for it.
                if (winKey && !kept && (down ? GetAsyncKeyState(int(data->vkCode)) < 0 : !(answer & kSendWinUp))) {
                    SendFor(answer & kSendMask, *data, 0);
                    return CallNextHookEx(nullptr, code, w, l);
                }
                heldWin = answer & kWithheld ? (kept ? kept : data->vkCode) : 0;
                SendFor(answer, *data, kept);
                if (answer & kSwallow) return 1;
            } else {
                if (ReleaseUnanswered(*data, winKey, down, kept)) return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

bool InFront(HWND window) {
    HWND front = GetForegroundWindow();
    return front && GetAncestor(front, GA_ROOT) == GetAncestor(window, GA_ROOT);
}

// Windows gives the foreground only to a program with the last input: an empty mouse move makes it this one.
bool TakeFront(HWND target) {
    SetForegroundWindow(target);
    if (InFront(target)) return true;
    INPUT nothing{};
    nothing.type = INPUT_MOUSE;
    SendInput(1, &nothing, sizeof(INPUT));
    SetForegroundWindow(target);
    return InFront(target);
}

LRESULT CALLBACK HelperProcedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    HWND target = reinterpret_cast<HWND>(w);
    const bool request = message == kActivate || message == kMinimize || message == kCloseWindow || message == kAltHeld || message == kQuit;
    if (request && !trust::Confirmed(program, message, target)) return 0;
    switch (message) {
    case kActivate:
        if (!IsWindow(target)) return 0;
        if (IsIconic(target)) ShowWindowAsync(target, SW_RESTORE);
        return TakeFront(target) ? 1 : 0;
    case kMinimize:
        if (!IsWindow(target)) return 0;
        ShowWindowAsync(target, SW_MINIMIZE);
        return 1;
    case kCloseWindow:
        // As its own close button: it may still ask about unsaved work.
        return IsWindow(target) && PostMessageW(target, WM_CLOSE, 0, 0) ? 1 : 0;
    case kAltHeld:
        return GetAsyncKeyState(VK_MENU) < 0 ? 1 : 0;
    case kVersion:
        return kHelperVersion;
    case kQuit:
    case WM_CLOSE:
        PostQuitMessage(0);
        return 1;
    case WM_TIMER:
        // With the app gone for a while there is nothing to help, and the file must be free for an update.
        if (trust::App(program)) appSeen = GetTickCount64();
        else if (GetTickCount64() - appSeen > 20000) PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, w, l);
    }
}

// ---- turning it on and off (elevated) ----

bool Register(bool on) {
    std::wstring folder = HelperFolder();
    if (folder.empty()) return false;
    std::wstring helper = folder + L"\\OneTaskBarHelper.exe";
    if (HWND running = Helper()) {
        DWORD process = 0;
        GetWindowThreadProcessId(running, &process);
        HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process);
        // Not kQuit, which is the app's to ask; a close from below administrator rights does not arrive.
        PostMessageW(running, WM_CLOSE, 0, 0);
        if (handle) {
            WaitForSingleObject(handle, 3000);
            CloseHandle(handle);
        }
    }
    if (on) {
        wchar_t self[MAX_PATH];
        CreateDirectoryW(folder.c_str(), nullptr);
        if (!GetModuleFileNameW(nullptr, self, MAX_PATH) || !CopyFileW(self, helper.c_str(), FALSE) || !trust::Keep(folder, self)) return false;
        return logon::RegisterElevated(kTask, helper, L"--admin-helper");
    }
    bool removed = !logon::Exists(kTask) || logon::Remove(kTask);
    DeleteFileW(helper.c_str());
    trust::Forget(folder);
    RemoveDirectoryW(folder.c_str());
    return removed;
}

}  // namespace

bool Registered() {
    int value = registered.load();
    if (value < 0) {
        value = logon::Exists(kTask) ? 1 : 0;
        registered = value;
    }
    return value == 1;
}

bool Outdated() {
    // Asked once for each helper window.
    static HWND asked = nullptr;
    static bool old = false;
    HWND helper = Registered() ? Helper() : nullptr;
    if (!helper) return false;
    if (helper != asked) {
        DWORD_PTR version = 0;
        SendMessageTimeoutW(helper, kVersion, 0, 0, SMTO_ABORTIFHUNG, 240, &version);
        old = int(version) < kHelperVersion;
        asked = helper;
    }
    return old;
}

struct SetResult {
    bool ok = false;
    std::wstring message;
};

SetResult SetInternal(bool on) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool before = Registered();
    changing = true;  // the earlier helper must not start again while its file is replaced
    outside::Result result = outside::Run(on ? L"--admin-elevate on" : L"--admin-elevate off", 190);
    changing = false;
    // What counts is what Windows now reports.
    registered = -1;
    bool now = Registered();
    SetResult outcome;
    // Turning it on again replaces an earlier helper: then only the result tells whether that happened.
    if (now == on && (before != on || result == outside::Result::kDone)) {
        outcome.ok = true;
        outcome.message = on ? L"관리자 권한 창 지원을 켰습니다" : L"관리자 권한 창 지원을 껐습니다";
        started = 0;
        if (on) EnsureRunning();
    } else if (result == outside::Result::kCancelled) {
        outcome.message = L"Windows 확인을 취소해 변경하지 않았습니다";
    } else if (result == outside::Result::kTimedOut) {
        outcome.message = L"Windows 확인이 끝나지 않아 변경하지 않았습니다";
    } else {
        outcome.message = L"관리자 권한 설정을 저장하지 못했습니다";
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return outcome;
}

std::wstring Set(bool on) { return SetInternal(on).message; }

void OfferUpdate() {
    static bool offered = false;
    if (offered || !Outdated()) return;
    offered = true;
    const std::wstring note = DataFolder() + L"\\helper-declined.txt";
    int declined = 0;
    if (FILE* file = _wfopen(note.c_str(), L"r")) {
        if (std::fscanf(file, "%d", &declined) != 1) declined = 0;
        std::fclose(file);
    }
    if (declined >= kHelperVersion) return;
    background::Run("AdminSupport.OfferUpdate", [note] {
        const int answer = MessageBoxW(nullptr,
            loc::Say(L"관리자 권한 도우미가 이전 버전입니다.\n업데이트해야 관리자 권한 게임에서 Windows 키와 Alt+Tab이 제대로 동작합니다.\n\n지금 업데이트할까요? 다음에 나오는 Windows 확인 창에서 '예'를 눌러 주세요.",
                     L"The administrator helper is an earlier version.\nUpdate it so the Windows key and Alt+Tab work properly in games run as administrator.\n\nUpdate now? Choose Yes in the Windows prompt that follows.",
                     L"管理者権限ヘルパーが以前のバージョンです。\n更新すると、管理者権限のゲームで Windows キーと Alt+Tab が正しく動作します。\n\n今すぐ更新しますか? 次に表示される Windows の確認で「はい」を選んでください。",
                     L"管理员权限助手是旧版本。\n更新后，Windows 键和 Alt+Tab 才能在以管理员身份运行的游戏中正常工作。\n\n现在更新吗？请在随后出现的 Windows 提示中选择“是”。"),
            L"One TaskBar", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND);
        if (answer != IDYES) {
            if (FILE* file = _wfopen(note.c_str(), L"w")) {
                std::fprintf(file, "%d", kHelperVersion);
                std::fclose(file);
            }
            return;
        }
        const SetResult outcome = SetInternal(true);
        Log("admin", "helper update asked from the notice: " + Narrow(outcome.message));
        const bool done = outcome.ok;
        MessageBoxW(nullptr, done ? loc::Say(L"도우미를 업데이트했습니다.", L"The helper was updated.", L"ヘルパーを更新しました。", L"助手已更新。")
                                  : loc::Say(L"도우미를 업데이트하지 못했습니다. 설정 > 일반 > 고급에서 다시 시도할 수 있습니다.", L"The helper was not updated. You can try again in Settings > General > Advanced.",
                                             L"ヘルパーを更新できませんでした。設定 > 一般 > 詳細からもう一度お試しください。", L"助手未更新。可在“设置 > 常规 > 高级”中重试。"),
                    L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
    });
}

void EnsureRunning() {
    if (changing || !Registered() || Helper()) return;
    ULONGLONG now = GetTickCount64();
    if (started && now - started < 30000) return;
    started = now;
    // The task scheduler may take its time.
    background::Run("AdminSupport.EnsureRunning", [] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (!logon::Start(kTask)) Log("admin", "helper did not start");
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

void Quit() {
    Ask(kQuit, nullptr);
}

bool Elevated(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process) return false;
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    // A process this user cannot even open is treated as elevated: that is what Windows answers for one.
    if (!handle) return GetLastError() == ERROR_ACCESS_DENIED;
    HANDLE token = nullptr;
    bool result = false;
    if (!OpenProcessToken(handle, TOKEN_QUERY, &token)) {
        result = GetLastError() == ERROR_ACCESS_DENIED;
    } else {
        TOKEN_ELEVATION elevation{};
        DWORD length = 0;
        result = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &length) && elevation.TokenIsElevated;
        CloseHandle(token);
    }
    CloseHandle(handle);
    return result;
}

bool Activate(HWND window) {
    if (!Registered() || !Elevated(window)) return false;
    if (Ask(kActivate, window)) return true;
    EnsureRunning();
    return false;
}

bool Front(HWND window) {
    HWND front = GetForegroundWindow();
    if (!window) return false;
    if (front && GetAncestor(front, GA_ROOT) == GetAncestor(window, GA_ROOT)) return true;
    // A check never moves the windows in use.
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) || !front || !Registered() || !Elevated(front)) return false;
    const bool done = Ask(kActivate, window);
    Log("activation", done ? "brought forward by the administrator helper" : "the administrator helper could not bring it forward");
    return done;
}

bool AltHeld() {
    if (GetAsyncKeyState(VK_MENU) < 0) return true;
    HWND front = GetForegroundWindow();
    return front && Registered() && Elevated(front) && Ask(kAltHeld, nullptr);
}

bool Minimize(HWND window) { return Registered() && Elevated(window) && Ask(kMinimize, window); }

void Close(HWND window) {
    if (PostMessageW(window, WM_CLOSE, 0, 0) || GetLastError() != ERROR_ACCESS_DENIED) return;
    if (Registered() && Ask(kCloseWindow, window)) {
        Log("admin", "window closed by the administrator helper");
        return;
    }
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process) return;
    wchar_t system[MAX_PATH];
    if (!GetSystemDirectoryW(system, MAX_PATH)) return;
    std::wstring file = std::wstring(system) + L"\\taskkill.exe", parameters = L"/PID " + std::to_wstring(process);
    ShellExecuteW(nullptr, L"runas", file.c_str(), parameters.c_str(), nullptr, SW_HIDE);
}

int RunHelper() {
    if (!SelfElevated()) return 2;
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\OneTaskBar.Native.AdminHelper");
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    program = trust::Program(HelperFolder());
    WNDCLASSW type{};
    type.lpfnWndProc = &HelperProcedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kHelperClass;
    RegisterClassW(&type);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kHelperClass, L"One TaskBar · Administrator helper", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    if (!window) return 1;
    // The app runs without administrator rights; these messages may come up to this window.
    for (UINT message : {kActivate, kMinimize, kQuit, kVersion, kAltHeld, kCloseWindow}) ChangeWindowMessageFilterEx(window, message, MSGFLT_ALLOW, nullptr);
    appSeen = GetTickCount64();
    SetTimer(window, 1, 3000, nullptr);
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, &Hook, type.hInstance, 0);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    if (hook) UnhookWindowsHookEx(hook);
    DestroyWindow(window);
    CloseHandle(single);
    return 0;
}

void RunElevate(const std::wstring& commandLine) {
    bool on = outside::Word(commandLine, L"--admin-elevate") == L"on";
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t self[MAX_PATH];
    outside::Result result = outside::Result::kFailed;
    std::wstring sid = logon::CurrentSid();
    if (GetModuleFileNameW(nullptr, self, MAX_PATH) && !sid.empty()) {
        std::wstring parameters = std::wstring(L"--admin-register ") + (on ? L"on " : L"off ") + sid;
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = L"runas";
        info.lpFile = self;
        info.lpParameters = parameters.c_str();
        info.nShow = SW_HIDE;
        if (ShellExecuteExW(&info) && info.hProcess) {
            DWORD code = 1;
            if (WaitForSingleObject(info.hProcess, 180000) == WAIT_OBJECT_0) GetExitCodeProcess(info.hProcess, &code);
            CloseHandle(info.hProcess);
            if (code == 0) result = outside::Result::kDone;
        } else if (GetLastError() == ERROR_CANCELLED) {
            result = outside::Result::kCancelled;
        }
    }
    outside::Finish(commandLine, result);
    if (SUCCEEDED(com)) CoUninitialize();
}

int RunRegister(const std::wstring& commandLine) {
    size_t at = commandLine.find(L"--admin-register ");
    if (at == std::wstring::npos || !SelfElevated()) return 2;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool on = outside::Word(commandLine, L"--admin-register") == L"on";
    size_t sid = commandLine.find(L' ', at + 17);
    // A standard user entering another account's password would register the task for that account instead.
    std::wstring passed = sid == std::wstring::npos ? std::wstring() : commandLine.substr(sid + 1);
    if (size_t end = passed.find_first_of(L" \t"); end != std::wstring::npos) passed.resize(end);
    if (passed.empty() || passed != logon::CurrentSid()) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 3;
    }
    bool done = Register(on);
    Log("admin", std::string(on ? "register " : "remove ") + (done ? "done" : "failed"));
    if (SUCCEEDED(com)) CoUninitialize();
    return done ? 0 : 1;
}

}  // namespace otb::admin
