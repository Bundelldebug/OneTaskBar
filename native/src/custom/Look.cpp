#include "custom/Look.h"
#include "shell/SamsungSelect.h"
#include "custom/MaximizedArea.h"

#include <dwmapi.h>
#include <oleauto.h>
#include <shldisp.h>
#include <shlobj.h>

#include <algorithm>
#include <set>

namespace otb::custom {
namespace {
std::set<HWND> rounded;
HWINEVENTHOOK hooks[3]{};
constexpr DWORD kCorner = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE

bool Eligible(HWND window) {
    if (!IsWindow(window) || !IsWindowVisible(window) || !IsZoomed(window)) return false;
    MONITORINFO info{sizeof(info)};
    RECT box{};
    // A maximized window covering the whole monitor is fullscreen (browser fullscreen, games): square corners.
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) && GetWindowRect(window, &box) && box.left <= info.rcMonitor.left &&
        box.top <= info.rcMonitor.top && box.right >= info.rcMonitor.right && box.bottom >= info.rcMonitor.bottom)
        return false;
    return true;
}

// BrowserFullscreen: a captionless browser window covering its monitor (video fullscreen) gets no DWM border, square
// corners and no resize frame, which otherwise leave a 1-2 px gap on every side; all of it is undone when it leaves.
struct Adjusted {
    HWND window = nullptr;
    int border = -1, corner = 0;
    LONG style = 0, applied = 0;
    bool borderSet = false, cornerSet = false;
} browser;
HWND checkedWindow = nullptr;
bool checkedBrowser = false;

bool BrowserPath(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring file = slash == std::wstring::npos ? path : path.substr(slash + 1);
    size_t dot = file.find_last_of(L'.');
    std::wstring name = dot == std::wstring::npos ? file : file.substr(0, dot);
    for (const wchar_t* known : {L"whale", L"chrome", L"msedge", L"firefox", L"brave", L"opera", L"vivaldi", L"samsunginternet"})
        if (lstrcmpiW(name.c_str(), known) == 0) return true;
    std::wstring lower = path;
    CharLowerW(lower.data());
    return lstrcmpiW(name.c_str(), L"Internet") == 0 && lower.find(L"\\samsung\\") != std::wstring::npos;
}

bool CoversMonitor(HWND window) {
    MONITORINFO info{sizeof(info)};
    RECT box{};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) || !GetWindowRect(window, &box)) return false;
    const RECT& m = info.rcMonitor;
    LONG style = GetWindowLongW(window, GWL_STYLE);
    return (style & WS_CAPTION) == 0 && box.left <= m.left && box.top <= m.top && box.right >= m.right && box.bottom >= m.bottom && box.left >= m.left - 24 &&
           box.top >= m.top - 24 && box.right <= m.right + 24 && box.bottom <= m.bottom + 24;
}

void RestoreBrowser() {
    HWND h = browser.window;
    browser.window = nullptr;
    if (!h || !IsWindow(h)) return;
    int value = 0;
    if (browser.borderSet && (FAILED(DwmGetWindowAttribute(h, 34, &value, sizeof(value))) || value == -2)) DwmSetWindowAttribute(h, 34, &browser.border, sizeof(int));
    if (browser.cornerSet && (FAILED(DwmGetWindowAttribute(h, kCorner, &value, sizeof(value))) || value == 1)) DwmSetWindowAttribute(h, kCorner, &browser.corner, sizeof(int));
    if (browser.style != browser.applied && GetWindowLongW(h, GWL_STYLE) == browser.applied) {
        SetWindowLongW(h, GWL_STYLE, browser.style);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
    }
}

void UpdateBrowser(HWND foreground) {
    if (browser.window && (foreground != browser.window || !IsWindow(browser.window) || !CoversMonitor(browser.window))) RestoreBrowser();
    if (!foreground || browser.window == foreground || !IsWindowVisible(foreground) || IsIconic(foreground)) return;
    if (checkedWindow != foreground) {
        checkedWindow = foreground;
        checkedBrowser = false;
        DWORD process = 0;
        GetWindowThreadProcessId(foreground, &process);
        if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
            wchar_t path[MAX_PATH];
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(handle, 0, path, &size)) checkedBrowser = BrowserPath(path);
            CloseHandle(handle);
        }
    }
    if (!checkedBrowser || !CoversMonitor(foreground)) return;
    browser = Adjusted{};
    browser.window = foreground;
    int none = -2, square = 1;
    if (FAILED(DwmGetWindowAttribute(foreground, 34, &browser.border, sizeof(int)))) browser.border = -1;
    if (FAILED(DwmGetWindowAttribute(foreground, kCorner, &browser.corner, sizeof(int)))) browser.corner = 0;
    browser.borderSet = SUCCEEDED(DwmSetWindowAttribute(foreground, 34, &none, sizeof(none)));
    browser.cornerSet = SUCCEEDED(DwmSetWindowAttribute(foreground, kCorner, &square, sizeof(square)));
    browser.style = GetWindowLongW(foreground, GWL_STYLE);
    browser.applied = browser.style & ~WS_THICKFRAME;
    if (browser.applied != browser.style) {
        SetWindowLongW(foreground, GWL_STYLE, browser.applied);
        SetWindowPos(foreground, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
    }
}

// Invoked by the existing coalesced foreground/location hook in replace mode only.
void FitMaximizedClient(HWND h) {
    static maxarea::Attempt attempt;
    attempt.Observe(h,h&&IsZoomed(h));
    DWORD owner=0;GetWindowThreadProcessId(h,&owner);
    MONITORINFO info{sizeof(info)};maxarea::View view;RECT next{};
    HMONITOR monitor=MonitorFromWindow(h,MONITOR_DEFAULTTONULL);
    if(!h||!owner||owner==GetCurrentProcessId()||
       !monitor||!GetMonitorInfoW(monitor,&info)||!maxarea::Scope(monitor,info)){
        attempt.Observe(nullptr,false);
        return;
    }
    if(!maxarea::Read(h,info,view)||!maxarea::Plan(view,next))return;
    // Its captured canvas is not a document: never fit the picker to rcWork.
    if(ai_select::IsSelectorWindow(h))return;
    // Even an asynchronous client which briefly accepts and then reverts must not loop.
    // Retry on a fresh maximize, a new foreground window, or a new negotiated area.
    if(attempt.Claim(h,owner,monitor,info.rcWork))maxarea::Position(h,next);
}

void Update() {
    ai_select::RefreshOrder();
    FitMaximizedClient(GetForegroundWindow());
    UpdateBrowser(GetForegroundWindow());
    if (!look.roundMaximized) {
        RestoreWindowCorners();
        return;
    }
    for (auto it = rounded.begin(); it != rounded.end();) {
        if (Eligible(*it)) {
            ++it;
            continue;
        }
        if (IsWindow(*it)) {
            int current = 0, automatic = 0;
            if (FAILED(DwmGetWindowAttribute(*it, kCorner, &current, sizeof(current))) || current == 2) DwmSetWindowAttribute(*it, kCorner, &automatic, sizeof(automatic));
        }
        it = rounded.erase(it);
    }
    HWND foreground = GetForegroundWindow();
    if (!foreground || rounded.count(foreground) || !Eligible(foreground)) return;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    if (process == GetCurrentProcessId()) return;
    int round = 2;  // DWMWCP_ROUND
    if (SUCCEEDED(DwmSetWindowAttribute(foreground, kCorner, &round, sizeof(round)))) rounded.insert(foreground);
}

// Moves and resizes arrive by the hundred while a window is dragged or a video plays: they are gathered and handled
// once, 150 ms after the burst began, so the UI thread is never busy with them.
UINT_PTR pendingTimer = 0;
void CALLBACK Settle(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    pendingTimer = 0;
    Update();
}
void CALLBACK Event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (object != OBJID_WINDOW || window != GetForegroundWindow())) return;
    if (!pendingTimer) pendingTimer = SetTimer(nullptr, 0, 150, &Settle);
}

std::vector<Place> Enumerate(const wchar_t* location) {
    std::vector<Place> result;
    IShellDispatch* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER, IID_IShellDispatch, reinterpret_cast<void**>(&shell))) || !shell) return result;
    VARIANT where;
    VariantInit(&where);
    where.vt = VT_BSTR;
    where.bstrVal = SysAllocString(location);
    Folder* folder = nullptr;
    if (SUCCEEDED(shell->NameSpace(where, &folder)) && folder) {
        FolderItems* items = nullptr;
        if (SUCCEEDED(folder->Items(&items)) && items) {
            long count = 0;
            items->get_Count(&count);
            for (long i = 0; i < count && i < 64; ++i) {
                VARIANT index;
                VariantInit(&index);
                index.vt = VT_I4;
                index.lVal = i;
                FolderItem* item = nullptr;
                if (FAILED(items->Item(index, &item)) || !item) continue;
                VARIANT_BOOL isFolder = VARIANT_FALSE;
                BSTR path = nullptr, name = nullptr;
                if (SUCCEEDED(item->get_IsFolder(&isFolder)) && isFolder && SUCCEEDED(item->get_Path(&path)) && SUCCEEDED(item->get_Name(&name)) && path && name &&
                    *path && *name) {
                    std::wstring p = path;
                    bool known = std::any_of(result.begin(), result.end(), [&](const Place& place) { return lstrcmpiW(place.path.c_str(), p.c_str()) == 0; });
                    if (!known) result.push_back({name, p});
                }
                if (path) SysFreeString(path);
                if (name) SysFreeString(name);
                item->Release();
            }
            items->Release();
        }
        folder->Release();
    }
    VariantClear(&where);
    shell->Release();
    return result;
}
}  // namespace

void ReloadLook(const Json& s) {
    look.dockOutline = s["DockOutline"].Bool(false);
    look.panelOutline = s["PanelOutline"].Bool(false);
    look.clickPreview = s["ClickShowsPreview"].Bool(true);
    bool round = s["RoundMaximizedWindows"].Bool(true);
    if (look.roundMaximized && !round) RestoreWindowCorners();
    look.roundMaximized = round;
}

void StartWindowCorners() {
    if (hooks[0]) return;
    hooks[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    hooks[1] = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, nullptr, &Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    hooks[2] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, &Event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Update();
}

void RestoreWindowCorners() {
    RestoreBrowser();
    int automatic = 0;
    for (HWND window : rounded)
        if (IsWindow(window)) DwmSetWindowAttribute(window, kCorner, &automatic, sizeof(automatic));
    rounded.clear();
}

void ExplorerPlaces(std::vector<Place>& pinned, std::vector<Place>& frequent) {
    static ULONGLONG loadedAt = 0;
    static std::vector<Place> cachedPinned, cachedFrequent;
    ULONGLONG now = GetTickCount64();
    if (!loadedAt || now - loadedAt > 4000) {
        auto quick = Enumerate(L"shell:::{679f85cb-0220-4080-b29b-5540cc05aab6}");
        auto usual = Enumerate(L"shell:::{3936E9E4-D92C-4EEE-A85A-BC16D5EA0819}");
        auto inUsual = [&](const Place& place) {
            return std::any_of(usual.begin(), usual.end(), [&](const Place& u) { return lstrcmpiW(u.path.c_str(), place.path.c_str()) == 0; });
        };
        cachedPinned.clear();
        cachedFrequent.clear();
        // Without a frequent list the two groups cannot be told apart, so nothing is shown as pinned.
        for (const auto& place : quick) {
            if (!usual.empty() && !inUsual(place)) cachedPinned.push_back(place);
            else if (cachedFrequent.size() < 10) cachedFrequent.push_back(place);
        }
        loadedAt = now;
    }
    pinned = cachedPinned;
    frequent = cachedFrequent;
}

bool IsExplorer(const std::wstring& appId, const std::wstring& executable) {
    if (lstrcmpiW(appId.c_str(), L"Microsoft.Windows.Explorer") == 0) return true;
    size_t slash = executable.find_last_of(L"\\/");
    std::wstring file = slash == std::wstring::npos ? executable : executable.substr(slash + 1);
    return lstrcmpiW(file.c_str(), L"explorer.exe") == 0;
}

bool IsWhale(const std::wstring& name, const std::wstring& executable) {
    size_t slash = executable.find_last_of(L"\\/");
    std::wstring file = slash == std::wstring::npos ? executable : executable.substr(slash + 1);
    if (lstrcmpiW(file.c_str(), L"whale.exe") == 0) return true;
    std::wstring lower = name;
    CharLowerW(lower.data());
    return (lower.find(L"웨일") != std::wstring::npos || lower.find(L"whale") != std::wstring::npos) && file.size() > 4 &&
           lstrcmpiW(file.substr(file.size() - 4).c_str(), L".exe") == 0;
}
}  // namespace otb::custom
