#include <windows.h>
#include <shellapi.h>
#include "system/OsdGate.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "core/Log.h"

namespace otb {

OsdGate* OsdGate::instance = nullptr;

namespace {

std::wstring LeaseFile() { return DataFolder() + L"\\native-osd-lease.txt"; }

ULONGLONG Started(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    DWORD code = 0;
    bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE && GetProcessTimes(process, &created, &exited, &kernel, &user);
    CloseHandle(process);
    return alive ? (ULONGLONG(created.dwHighDateTime) << 32 | created.dwLowDateTime) : 0;
}

bool Explorer(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[MAX_PATH]{};
    DWORD size = MAX_PATH;
    bool found = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
    CloseHandle(process);
    if (!found) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    return _wcsicmp(name ? name + 1 : path, L"explorer.exe") == 0;
}

// NativeOsdGate.Candidate / Eligible: one of Explorer's two OSD host classes, in window band 18 (ZBID_ABOVELOCK_UX);
// `requireChild` also asks for the content that makes it the volume bar.
bool Eligible(HWND window, bool requireChild) {
    if (!window || !IsWindow(window)) return false;
    wchar_t name[128]{};
    GetClassNameW(window, name, 128);
    bool island = wcscmp(name, L"XamlExplorerHostIslandWindow") == 0, host = wcscmp(name, L"NativeHWNDHost") == 0;
    if (!island && !host) return false;
    using BandFn = BOOL(WINAPI*)(HWND, DWORD*);
    static BandFn band = reinterpret_cast<BandFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetWindowBand")));
    DWORD value = 0, pid = 0;
    if (!band || !band(window, &value) || value != 18) return false;
    GetWindowThreadProcessId(window, &pid);
    if (!Explorer(pid)) return false;
    if (!requireChild) return true;
    return host ? FindWindowExW(window, nullptr, L"DirectUIHWND", nullptr) != nullptr
                : FindWindowExW(window, nullptr, L"Windows.UI.Composition.DesktopWindowContentBridge", L"DesktopWindowXamlSource") != nullptr;
}

bool Masked(HWND window) {
    COLORREF color = 0;
    BYTE alpha = 255;
    DWORD flags = 0;
    return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) && GetLayeredWindowAttributes(window, &color, &alpha, &flags) && (flags & LWA_ALPHA) &&
           alpha == 0;
}

}  // namespace

OsdGate::OsdGate(std::function<bool()> replaceWith) : replace(std::move(replaceWith)) {
    Recover();
    instance = this;
    hook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, nullptr, &OsdGate::Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Refresh();
}

OsdGate::~OsdGate() {
    if (hook) UnhookWinEvent(hook);
    instance = nullptr;
    records.erase(std::remove_if(records.begin(), records.end(), [](const Record& record) { return Restore(record); }), records.end());
    if (records.empty()) DeleteFileW(LeaseFile().c_str());
    else Save();
}

void OsdGate::Save() const {
    FILE* file = _wfopen(LeaseFile().c_str(), L"wb");
    if (!file) return;
    std::fprintf(file, "%lu %llu\n", GetCurrentProcessId(), static_cast<unsigned long long>(Started(GetCurrentProcessId())));
    for (const auto& r : records)
        std::fprintf(file, "%llu %lu %lld %lu %lu %u\n", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(r.window)), r.pid,
                     static_cast<long long>(r.style), static_cast<unsigned long>(r.color), r.flags, unsigned(r.alpha));
    std::fclose(file);
}

bool OsdGate::Restore(const Record& r) {
    if (!IsWindow(r.window)) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(r.window, &pid);
    if (pid != r.pid || !Eligible(r.window, false)) return true;
    if (!(r.style & WS_EX_LAYERED)) {
        SetWindowLongPtrW(r.window, GWL_EXSTYLE, GetWindowLongPtrW(r.window, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_LAYERED));
        return !(GetWindowLongPtrW(r.window, GWL_EXSTYLE) & WS_EX_LAYERED);
    }
    return SetLayeredWindowAttributes(r.window, r.color, r.alpha, r.flags) != FALSE;
}

void OsdGate::Recover() {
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

void OsdGate::Acquire(HWND window) {
    if (!Eligible(window, false)) return;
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
        // Layered by other means (UpdateLayeredWindow): its state could not be given back.
        if ((r.style & WS_EX_LAYERED) && !layered) return;
        r.alpha = layered ? alpha : BYTE(255);
        records.push_back(r);
        Save();  // written before the window is touched
    }
    SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) | WS_EX_LAYERED);
    if (!SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA)) {
        auto at = std::find_if(records.begin(), records.end(), [window](const Record& r) { return r.window == window; });
        if (at != records.end()) {
            Restore(*at);
            records.erase(at);
            Save();
        }
        Log("osd", "host did not accept a temporary alpha mask");
    }
}

void OsdGate::Refresh() {
    for (const wchar_t* name : {L"XamlExplorerHostIslandWindow", L"NativeHWNDHost"}) {
        HWND window = nullptr;
        for (int i = 0; i < 64 && (window = FindWindowExW(nullptr, window, name, nullptr)) != nullptr; ++i) Acquire(window);
    }
}

void CALLBACK OsdGate::Event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    OsdGate* gate = instance;
    if (!gate || !window || object != OBJID_WINDOW || child != CHILDID_SELF) return;
    if (event == EVENT_OBJECT_DESTROY) {
        auto end = std::remove_if(gate->records.begin(), gate->records.end(), [window](const Record& r) { return r.window == window; });
        if (end != gate->records.end()) {
            gate->records.erase(end, gate->records.end());
            gate->Save();
        }
        return;
    }
    HWND root = GetAncestor(window, GA_ROOT);
    if (!root) root = window;
    if (event == EVENT_OBJECT_CREATE) {
        gate->Acquire(root);
        return;
    }
    if (event != EVENT_OBJECT_SHOW || root != window || !Eligible(window, true)) return;
    // over an exclusive fullscreen game our own bar cannot be drawn, so Windows' indicator is given back there
    // (a fullscreen video or browser is composited normally and keeps ours).
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN) {
        auto at = std::find_if(gate->records.begin(), gate->records.end(), [window](const Record& r) { return r.window == window; });
        if (at != gate->records.end()) {
            Restore(*at);
            gate->records.erase(at);
            gate->Save();
        }
        return;
    }
    gate->Acquire(window);
    if (gate->replace && gate->replace()) ShowWindowAsync(window, SW_HIDE);
}

}  // namespace otb
