#include "shell/AdminTrust.h"

#include <fstream>
#include <iterator>
#include <mutex>

#include "core/Log.h"
#include "shell/AppControl.h"

namespace otb::admin::trust {

namespace {

std::mutex gate;
UINT asking = 0;
HWND askingFor = nullptr;

std::wstring File(const std::wstring& folder) { return folder + L"\\app.txt"; }

std::wstring ProgramOf(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    HANDLE handle = process ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) : nullptr;
    if (!handle) return {};
    wchar_t path[32768];
    DWORD length = 32768;
    const bool read = QueryFullProcessImageNameW(handle, 0, path, &length) != FALSE;
    CloseHandle(handle);
    return read ? std::wstring(path, length) : std::wstring();
}

void Asking(UINT message, HWND target) {
    std::lock_guard lock(gate);
    asking = message;
    askingFor = target;
}

}  // namespace

bool Request(HWND helper, UINT message, HWND target) {
    static std::mutex one;  // two threads may ask; the helper confirms one request at a time
    std::unique_lock lock(one, std::try_to_lock);
    if (!lock) return false;
    Asking(message, target);
    DWORD_PTR answer = 0;
    // While this waits, the helper's question still reaches this thread's windows.
    const bool sent = SendMessageTimeoutW(helper, message, reinterpret_cast<WPARAM>(target), 0, SMTO_ABORTIFHUNG, 240, &answer) != 0;
    Asking(0, nullptr);
    return sent && answer == 1;
}

LRESULT Answer(UINT message, HWND target) {
    std::lock_guard lock(gate);
    return message && message == asking && target == askingFor ? 1 : 0;
}

HWND App(const std::wstring& program) {
    if (program.empty()) return nullptr;
    // Another program may have a window of this name too: look at each.
    static HWND known = nullptr;
    static DWORD knownProcess = 0;
    DWORD process = 0;
    if (known && GetWindowThreadProcessId(known, &process) && process == knownProcess) return known;
    known = nullptr;
    for (HWND at = nullptr; (at = FindWindowExW(nullptr, at, AppControl::kClass, nullptr)) != nullptr;) {
        if (_wcsicmp(ProgramOf(at).c_str(), program.c_str()) != 0) continue;
        GetWindowThreadProcessId(at, &knownProcess);
        return known = at;
    }
    return nullptr;
}

bool Confirmed(const std::wstring& program, UINT message, HWND target) {
    HWND app = App(program);
    DWORD_PTR answer = 0;
    return app && SendMessageTimeoutW(app, kConfirm, message, reinterpret_cast<LPARAM>(target), SMTO_ABORTIFHUNG, 120, &answer) && answer == 1;
}

std::wstring Program(const std::wstring& folder) {
    std::ifstream file(File(folder).c_str(), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return Widen(text);
}

bool Keep(const std::wstring& folder, const std::wstring& program) {
    std::ofstream file(File(folder).c_str(), std::ios::binary | std::ios::trunc);
    file << Narrow(program);
    file.close();
    return file.good();
}

void Forget(const std::wstring& folder) { DeleteFileW(File(folder).c_str()); }

bool SelfTest() {
    bool passed = true;
    auto check = [&passed](bool ok, const char* name) {
        Log("admin-trust-test", std::string(ok ? "pass " : "FAIL ") + name);
        passed = passed && ok;
    };
    static std::wstring program;
    constexpr UINT kDo = WM_APP + 1, kOther = WM_APP + 2;
    WNDCLASSW helperType{};
    helperType.lpfnWndProc = [](HWND window, UINT message, WPARAM w, LPARAM l) -> LRESULT {
        if (message == kDo || message == kOther) return Confirmed(program, message, reinterpret_cast<HWND>(w)) ? 1 : 0;
        return DefWindowProcW(window, message, w, l);
    };
    helperType.hInstance = GetModuleHandleW(nullptr);
    helperType.lpszClassName = L"OneTaskBar.Native.AdminTrustCheck";
    RegisterClassW(&helperType);
    HWND helper = CreateWindowExW(0, helperType.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, helperType.hInstance, nullptr);
    AppControl app(false);
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);

    program = DataFolder() + L"\\someone-else.exe";
    check(!Request(helper, kDo, helper), "a control window of another program is refused");
    program = self;
    check(App(program) != nullptr && Request(helper, kDo, helper), "the app's own request is done");
    check(SendMessageW(helper, kDo, reinterpret_cast<WPARAM>(helper), 0) == 0, "the same message without the app asking is refused");
    Asking(kOther, helper);
    check(SendMessageW(helper, kDo, reinterpret_cast<WPARAM>(helper), 0) == 0, "another request than the one asked is refused");
    Asking(kDo, helper);
    check(SendMessageW(helper, kDo, reinterpret_cast<WPARAM>(GetDesktopWindow()), 0) == 0, "another window than the one asked for is refused");
    Asking(0, nullptr);
    const std::wstring folder = DataFolder();
    check(Program(folder).empty() && Keep(folder, program) && Program(folder) == program, "the program file is kept and read back");
    Forget(folder);
    check(Program(folder).empty(), "and forgotten");
    DestroyWindow(helper);
    return passed;
}

}  // namespace otb::admin::trust
