#include "system/CatalogRefresh.h"

#include <objbase.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <thread>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "shell/Pins.h"

namespace otb {

namespace {

constexpr wchar_t kClass[] = L"OneTaskBarNativeCatalog";
constexpr UINT kRead = WM_APP + 1;
constexpr UINT kShellChange = WM_APP + 2;
constexpr UINT kSchedule = WM_APP + 3;
constexpr UINT_PTR kChangeTimer = 1;
constexpr UINT kDebounceMs = 1200;
constexpr ULONGLONG kRefreshCooldownMs = 5000;
// Windows also tells of changes that leave the list as it was, some of them every few seconds. After one of those the
// next is looked at no sooner than this; opening the app screen reads the list at once all the same.
constexpr ULONGLONG kQuietMs = 60000;

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(std::towlower(c));
    return text;
}

bool Setting(const char* key) { return Json::ReadFile(LegacyDataFolder() + L"\\settings.json")[key].Bool(false); }

}  // namespace

CatalogRefresh::CatalogRefresh() {
    WNDCLASSW type{};
    type.lpfnWndProc = Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kClass;
    RegisterClassW(&type);
    window = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    if (window) {
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        WatchShell();
    }
}

CatalogRefresh::~CatalogRefresh() {
    UnwatchShell();
    if (window) {
        KillTimer(window, kChangeTimer);
        DestroyWindow(window);
    }
}

void CatalogRefresh::WatchShell() {
    if (!window) return;
    struct WatchedFolder {
        REFKNOWNFOLDERID id;
        BOOL recursive;
    };
    const WatchedFolder targets[] = {
        {FOLDERID_AppsFolder, FALSE},
        {FOLDERID_Programs, TRUE},
        {FOLDERID_CommonPrograms, TRUE},
    };
    std::vector<PIDLIST_ABSOLUTE> owned;
    std::vector<SHChangeNotifyEntry> entries;
    for (const auto& target : targets) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHGetKnownFolderIDList(target.id, 0, nullptr, &pidl)) && pidl) {
            owned.push_back(pidl);
            entries.push_back(SHChangeNotifyEntry{pidl, target.recursive});
        }
    }
    if (!entries.empty()) {
        constexpr LONG kEvents = SHCNE_CREATE | SHCNE_DELETE | SHCNE_RENAMEITEM | SHCNE_MKDIR | SHCNE_RMDIR |
                                 SHCNE_UPDATEDIR | SHCNE_UPDATEITEM | SHCNE_ASSOCCHANGED;
        shellWatch = SHChangeNotifyRegister(window, SHCNRF_ShellLevel | SHCNRF_InterruptLevel, kEvents, kShellChange,
                                            int(entries.size()), entries.data());
    }
    for (PIDLIST_ABSOLUTE pidl : owned) CoTaskMemFree(pidl);
}

void CatalogRefresh::UnwatchShell() {
    if (shellWatch) {
        SHChangeNotifyDeregister(shellWatch);
        shellWatch = 0;
    }
}

void CatalogRefresh::Refresh(bool force) {
    if (!window) return;
    if (reading) {
        if (force) pendingForce = true;
        return;
    }
    if (!force && read && GetTickCount64() - read < kRefreshCooldownMs) return;
    reading = true;
    pendingForce = false;
    HWND target = window;
    background::Run("CatalogRefresh.Refresh", [target] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto* found = new std::vector<InstalledApp>(catalog::Read());
        if (SUCCEEDED(ready)) CoUninitialize();
        if (!PostMessageW(target, kRead, 0, reinterpret_cast<LPARAM>(found))) delete found;
    });
}

void CatalogRefresh::ScheduleRefresh(const std::vector<std::wstring>& invalidateSources) {
    if (!window) return;
    if (!invalidateSources.empty()) {
        std::lock_guard lock(pendingLock);
        for (const auto& src : invalidateSources) {
            if (!src.empty()) pendingInvalidations.push_back(src);
        }
    }
    PostMessageW(window, kSchedule, 0, 0);
}

bool CatalogRefresh::Group(bool windows, bool enabled) {
    std::map<std::wstring, std::wstring> groups;
    for (const auto& app : apps) groups[Lower(app.appId)] = windows ? app.folder : catalog::Kind(app.name, app.appId);
    auto of = [&](const std::wstring& key) {
        auto found = groups.find(Lower(key));
        return found == groups.end() ? std::wstring() : found->second;
    };
    return data::ApplyGroups(windows ? L"folder:windows:" : L"folder:auto:", of, enabled, windows ? 1 : 3);
}

void CatalogRefresh::InvalidateDiff() {
    std::map<std::wstring, std::pair<std::wstring, std::wstring>> next;
    bool invalidated = false;
    for (const auto& app : apps) {
        std::wstring key = Lower(app.appId);
        auto entry = std::make_pair(app.name, app.target);
        auto prev = previousApps.find(key);
        const bool isNewOrChanged = !previousApps.empty() && (prev == previousApps.end() || prev->second != entry);
        if (isNewOrChanged) {
            Icons::InvalidateSource(L"shell:AppsFolder\\" + app.appId);
            if (!app.target.empty()) Icons::InvalidateSource(app.target);
            invalidated = true;
        }
        next.emplace(std::move(key), std::move(entry));
    }
    previousApps = std::move(next);
    if (invalidated && iconsChanged) iconsChanged();
}

void CatalogRefresh::Apply() {
    std::vector<std::pair<std::wstring, std::wstring>> rows;
    std::vector<data::AppRef> installed;
    for (const auto& app : apps) {
        rows.emplace_back(app.name, app.appId);
        data::AppRef ref{app.appId, app.name, app.appId, L"", L""};
        if (!app.target.empty()) {
            ref.target = app.target;
            if (app.target.size() > 4 && _wcsicmp(app.target.c_str() + app.target.size() - 4, L".exe") == 0)
                ref.executable = app.target;
        } else if (app.appId.size() > 3 && app.appId[1] == L':' &&
                   GetFileAttributesW(app.appId.c_str()) != INVALID_FILE_ATTRIBUTES) {
            ref.target = ref.executable = app.appId;
        }
        installed.push_back(std::move(ref));
    }
    InvalidateDiff();
    std::vector<std::pair<std::wstring, std::wstring>> seen = rows;
    for (size_t i = 0; i < seen.size(); ++i) (seen[i].first += L'\n') += apps[i].target + L'\n' + apps[i].folder;
    unchanged = seen == previousRows;
    previousRows = std::move(seen);
    bool wrote = data::SaveCatalog(rows);
    wrote = data::ReconcileAppScreen(installed) || wrote;
    if (Setting("GroupAppsByStartMenu")) wrote = Group(true, true) || wrote;
    if (Setting("AutoFolderApps")) wrote = Group(false, true) || wrote;
    if (unchanged && !wrote) return;
    size_t foldered = std::count_if(apps.begin(), apps.end(), [](const InstalledApp& app) { return !app.folder.empty(); });
    Log("catalog", std::to_string(apps.size()) + " apps, " + std::to_string(foldered) + " in Start folders, windows " + (Setting("GroupAppsByStartMenu") ? "on" : "off") +
                       ", auto " + (Setting("AutoFolderApps") ? "on" : "off") + (data::Writable() ? "" : ", read only") + (wrote ? ", files updated" : ""));
    if (wrote && changed) changed();
}

void CatalogRefresh::ApplySetting(const char* key) {
    bool windows = std::string(key) == "GroupAppsByStartMenu";
    if (apps.empty()) {
        // Nothing read yet: turning on is done when it is; turning off needs no list.
        if (!Setting(key) && Group(windows, false) && changed) changed();
        Refresh();
        return;
    }
    if (Group(windows, Setting(key)) && changed) changed();
}

LRESULT CALLBACK CatalogRefresh::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<CatalogRefresh*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == kRead) {
        std::unique_ptr<std::vector<InstalledApp>> found(reinterpret_cast<std::vector<InstalledApp>*>(l));
        if (self) {
            self->reading = false;
            self->read = GetTickCount64();
            if (!found->empty()) {
                self->apps = std::move(*found);
                self->Apply();
            }
            if (self->pendingForce) self->Refresh(true);
        }
        return 0;
    }
    if (message == kShellChange && self) {
        ULONGLONG wait = kDebounceMs;
        if (self->unchanged) {
            const ULONGLONG since = GetTickCount64() - self->read;
            if (since + kDebounceMs < kQuietMs) wait = kQuietMs - since;
        }
        SetTimer(window, kChangeTimer, UINT(wait), nullptr);
        return 0;
    }
    if (message == WM_TIMER && w == kChangeTimer && self) {
        KillTimer(window, kChangeTimer);
        if (Icons::MarkAppIconsStale() && self->iconsChanged) self->iconsChanged();
        self->Refresh(true);
        return 0;
    }
    if (message == kSchedule && self) {
        std::vector<std::wstring> sources;
        {
            std::lock_guard lock(self->pendingLock);
            sources.swap(self->pendingInvalidations);
        }
        for (const auto& src : sources) Icons::InvalidateSource(src);
        if (!sources.empty() && self->iconsChanged) self->iconsChanged();
        self->Refresh(true);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

}  // namespace otb
