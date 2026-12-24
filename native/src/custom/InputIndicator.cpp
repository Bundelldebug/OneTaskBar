#include "custom/InputIndicator.h"

#include <shldisp.h>
#include <shlobj.h>
#include <imm.h>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <chrono>

#include "ui/Draw.h"

namespace otb::custom {
namespace {
int layouts = -1;
bool korean = false, ime = false;
ULONGLONG layoutsUntil = 0;
std::wstring last = L"A";

std::mutex layoutsGate;  // read from the dock's thread (InputSlot) and the label worker
void ReadLayouts() {
    std::lock_guard<std::mutex> lock(layoutsGate);
    ULONGLONG now = GetTickCount64();
    if (now < layoutsUntil) return;
    layoutsUntil = now + 5000;
    int count = GetKeyboardLayoutList(0, nullptr);
    std::vector<HKL> list(size_t(std::max(0, count)));
    if (count > 0) GetKeyboardLayoutList(count, list.data());
    layouts = count;
    korean = ime = false;
    for (HKL item : list) {
        int primary = int(reinterpret_cast<ULONG_PTR>(item) & 0x3FF);
        if (primary == 0x12) korean = true;
        if (primary == 0x12 || primary == 0x11 || primary == 0x04) ime = true;
    }
}
}  // namespace

float InputSlot() {
    ReadLayouts();
    std::lock_guard<std::mutex> lock(layoutsGate);
    return layouts > 1 || ime ? 24.f : 0.f;
}

std::wstring ReadLabel() {
    HWND window = GetForegroundWindow();
    if (!window) return last;
    DWORD process = 0, thread = GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) return last;
    int language = int(reinterpret_cast<ULONG_PTR>(GetKeyboardLayout(thread)) & 0xFFFF), primary = language & 0x3FF;
    bool open = false;
    if (primary == 0x12 || primary == 0x11 || primary == 0x04) {
        if (HWND imeWindow = ImmGetDefaultIMEWnd(window)) {
            DWORD_PTR result = 0;
            // WM_IME_CONTROL: Korean IMEs stay open in English mode, so Hangul is the NATIVE bit of the conversion
            // mode (IMC_GETCONVERSIONMODE 1); the others report native input through IMC_GETOPENSTATUS (5).
            if (SendMessageTimeoutW(imeWindow, 0x283, primary == 0x12 ? 1 : 5, 0, SMTO_ABORTIFHUNG, 30, &result))
                open = primary == 0x12 ? (result & 1) != 0 : result != 0;
            else return last;
        }
    }
    std::wstring text;
    if (primary == 0x12) text = open ? L"한" : L"A";
    else if (primary == 0x11) text = open ? L"あ" : L"A";
    else if (primary == 0x04) text = open ? L"中" : L"英";
    else if (primary == 0x09) {
        ReadLayouts();
        bool hasKorean;
        {
            std::lock_guard<std::mutex> lock(layoutsGate);
            hasKorean = korean;
        }
        text = hasKorean ? L"A" : L"ENG";
    } else {
        wchar_t name[16]{};
        text = GetLocaleInfoW(MAKELCID(language, SORT_DEFAULT), LOCALE_SABBREVLANGNAME, name, 16) ? name : L"?";
    }
    last = text;
    return text;
}

namespace {
std::mutex labelGate;
std::wstring shared = L"A";
HWND notifyTarget = nullptr;
UINT notifyMessage = 0;
std::atomic<bool> started{false};
std::thread labelWorker;
std::condition_variable labelWake;
bool stopping = false;
}  // namespace

void WatchInputLabel(HWND target, UINT message) {
    std::lock_guard<std::mutex> lock(labelGate);
    notifyTarget = target;
    notifyMessage = message;
}

// The IME is asked from a worker (250 ms active, 500 ms idle; gated by foreground window/last input time),
// so the dock's thread never polls or waits on a busy app.
std::wstring InputLabel() {
    if (!started.exchange(true)) {
        stopping = false;
        labelWorker = std::thread([] {
            HWND lastWindow = nullptr;
            DWORD lastInputTime = 0;
            ULONGLONG lastReadAt = 0;
            for (;;) {
                HWND window = GetForegroundWindow();
                LASTINPUTINFO lii{sizeof(lii)};
                const bool haveInput = GetLastInputInfo(&lii) != FALSE;
                const ULONGLONG now = GetTickCount64();
                const bool activeInput = haveInput && (GetTickCount() - lii.dwTime < 3000);
                const bool needRead = !lastReadAt || window != lastWindow ||
                                      (haveInput && lii.dwTime != lastInputTime) ||
                                      now - lastReadAt >= 2000;
                HWND postTarget = nullptr;
                UINT postMessage = 0;
                if (needRead) {
                    lastWindow = window;
                    if (haveInput) lastInputTime = lii.dwTime;
                    lastReadAt = now;
                    std::wstring next = ReadLabel();
                    std::lock_guard<std::mutex> lock(labelGate);
                    if (next != shared) {
                        shared = std::move(next);
                        postTarget = notifyTarget;
                        postMessage = notifyMessage;
                    }
                }
                if (postTarget && postMessage) PostMessageW(postTarget, postMessage, 0, 0);
                std::unique_lock<std::mutex> lock(labelGate);
                if (labelWake.wait_for(lock, std::chrono::milliseconds(activeInput ? 250 : 500), [] { return stopping; })) break;
            }
        });
    }
    std::lock_guard<std::mutex> lock(labelGate);
    return shared;
}

void StopInputIndicator() {
    {
        std::lock_guard<std::mutex> lock(labelGate);
        stopping = true;
        notifyTarget = nullptr;
        notifyMessage = 0;
    }
    labelWake.notify_all();
    if (labelWorker.joinable()) labelWorker.join();
    started = false;
}

void OpenInputSwitcher() { shell::WindowsKey(VK_SPACE); }

void ToggleDesktop() {
    IShellDispatch4* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER, IID_IShellDispatch4, reinterpret_cast<void**>(&shell))) && shell) {
        HRESULT result = shell->ToggleDesktop();
        shell->Release();
        if (SUCCEEDED(result)) return;
    }
    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) PostMessageW(tray, WM_COMMAND, 407, 0);
}
}  // namespace otb::custom
