#include "system/ToastGate.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "core/Log.h"

namespace otb {

ToastGate* ToastGate::instance = nullptr;

namespace {

constexpr LONG_PTR kMask = WS_EX_LAYERED | WS_EX_TRANSPARENT;

std::wstring LeaseFile() { return DataFolder() + L"\\native-toast-lease.txt"; }

ULONGLONG Started(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    DWORD code = 0;
    bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE && GetProcessTimes(process, &created, &exited, &kernel, &user);
    CloseHandle(process);
    return alive ? (ULONGLONG(created.dwHighDateTime) << 32 | created.dwLowDateTime) : 0;
}

bool CoreWindow(HWND window) {
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    return wcscmp(name, L"Windows.UI.Core.CoreWindow") == 0;
}

// NativeToastGate.Candidate / Eligible. Other shell CoreWindows (Start, the notification centre) are left alone.
bool Eligible(HWND window) {
    if (!window || !IsWindow(window) || GetAncestor(window, GA_ROOT) != window || !CoreWindow(window)) return false;
    wchar_t title[128]{};
    GetWindowTextW(window, title, 128);
    if (wcscmp(title, L"New notification") != 0 && wcscmp(title, L"새 알림") != 0 && wcscmp(title, L"새로운 알림") != 0) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[MAX_PATH * 2]{};
    DWORD size = ARRAYSIZE(path);
    bool found = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
    CloseHandle(process);
    if (!found) return false;
    const wchar_t* file = wcsrchr(path, L'\\');
    file = file ? file + 1 : path;
    return _wcsicmp(file, L"ShellExperienceHost.exe") == 0 || _wcsicmp(file, L"ShellHost.exe") == 0;
}

bool Masked(HWND window) {
    COLORREF color = 0;
    BYTE alpha = 255;
    DWORD flags = 0;
    return (GetWindowLongPtrW(window, GWL_EXSTYLE) & kMask) == kMask && GetLayeredWindowAttributes(window, &color, &alpha, &flags) && (flags & LWA_ALPHA) &&
           alpha == 0;
}

}  // namespace

ToastGate::ToastGate(std::function<bool()> popups) : active(std::move(popups)) {
    Recover();
    instance = this;
    lifecycle = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr, &ToastGate::Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    names = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, &ToastGate::Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Refresh();
}

ToastGate::~ToastGate() {
    if (lifecycle) UnhookWinEvent(lifecycle);
    if (names) UnhookWinEvent(names);
    instance = nullptr;
    Release();
}

void ToastGate::Release() {
    records.erase(std::remove_if(records.begin(), records.end(), [](const Record& record) { return Restore(record); }), records.end());
    if (records.empty()) DeleteFileW(LeaseFile().c_str());
    else Save();
}

void ToastGate::Save() const {
    FILE* file = _wfopen(LeaseFile().c_str(), L"wb");
    if (!file) return;
    std::fprintf(file, "%lu %llu\n", GetCurrentProcessId(), static_cast<unsigned long long>(Started(GetCurrentProcessId())));
    for (const auto& r : records)
        std::fprintf(file, "%llu %lu %lld %lu %lu %u\n", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(r.window)), r.pid,
                     static_cast<long long>(r.style), static_cast<unsigned long>(r.color), r.flags, unsigned(r.alpha));
    std::fclose(file);
}

bool ToastGate::Restore(const Record& r) {
    if (!IsWindow(r.window)) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(r.window, &pid);
    if (pid != r.pid || !CoreWindow(r.window)) return true;
    bool restored = true;
    if (r.style & WS_EX_LAYERED) restored = SetLayeredWindowAttributes(r.window, r.color, r.alpha, r.flags) != FALSE;
    SetWindowLongPtrW(r.window, GWL_EXSTYLE, (GetWindowLongPtrW(r.window, GWL_EXSTYLE) & ~kMask) | (r.style & kMask));
    return restored && (GetWindowLongPtrW(r.window, GWL_EXSTYLE) & kMask) == (r.style & kMask);
}

void ToastGate::Recover() {
    FILE* file = _wfopen(LeaseFile().c_str(), L"rb");
    if (!file) return;
    unsigned long owner = 0;
    unsigned long long started = 0;
    bool restored = true;
    if (std::fscanf(file, "%lu %llu", &owner, &started) == 2) {
        if (started != 0 && Started(owner) == started) {
            std::fclose(file);
            return;  // its owner still runs
        }
        unsigned long long window = 0;
        unsigned long pid = 0, color = 0, flags = 0;
        long long style = 0;
        unsigned alpha = 255;
        while (std::fscanf(file, "%llu %lu %lld %lu %lu %u", &window, &pid, &style, &color, &flags, &alpha) == 6) {
            Record r;
            r.window = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(window));
            r.pid = pid;
            r.style = LONG_PTR(style);
            r.color = COLORREF(color);
            r.flags = flags;
            r.alpha = BYTE(alpha);
            restored = Restore(r) && restored;
        }
    }
    std::fclose(file);
    if (restored) DeleteFileW(LeaseFile().c_str());
}

void ToastGate::Acquire(HWND window) {
    if (!active || !active() || !Eligible(window)) return;
    auto found = std::find_if(records.begin(), records.end(), [window](const Record& r) { return r.window == window; });
    if (found != records.end() && Masked(window)) return;
    if (found == records.end()) {
        if (Masked(window)) return;
        Record r;
        r.window = window;
        GetWindowThreadProcessId(window, &r.pid);
        r.style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        BYTE alpha = 255;
        bool layered = GetLayeredWindowAttributes(window, &r.color, &alpha, &r.flags) != FALSE;
        // Layered by other means: its state could not be given back.
        if ((r.style & WS_EX_LAYERED) && !layered) return;
        r.alpha = layered ? alpha : BYTE(255);
        records.push_back(r);
        Save();  // written before the window is touched
    }
    SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) | kMask);
    if (!SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA)) {
        auto at = std::find_if(records.begin(), records.end(), [window](const Record& r) { return r.window == window; });
        if (at != records.end()) {
            Restore(*at);
            records.erase(at);
            Save();
        }
        Log("toast", "the popup did not accept a temporary alpha mask");
    }
}

void ToastGate::Refresh() {
    if (!active || !active()) {
        Release();
        return;
    }
    HWND window = nullptr;
    for (int i = 0; i < 80 && (window = FindWindowExW(nullptr, window, L"Windows.UI.Core.CoreWindow", nullptr)) != nullptr; ++i) Acquire(window);
}

void CALLBACK ToastGate::Event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    ToastGate* gate = instance;
    if (!gate || !window || object != OBJID_WINDOW || child != CHILDID_SELF) return;
    if (event == EVENT_OBJECT_DESTROY) {
        auto end = std::remove_if(gate->records.begin(), gate->records.end(), [window](const Record& r) { return r.window == window; });
        if (end != gate->records.end()) {
            gate->records.erase(end, gate->records.end());
            gate->Save();
        }
        return;
    }
    if (event == EVENT_OBJECT_CREATE || event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_NAMECHANGE) gate->Acquire(window);
}

}  // namespace otb
