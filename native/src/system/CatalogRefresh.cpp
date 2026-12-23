#include "system/CatalogRefresh.h"

#include <objbase.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <thread>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb {

namespace {

constexpr wchar_t kClass[] = L"OneTaskBarNativeCatalog";
constexpr UINT kRead = WM_APP + 1;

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
    if (window) SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

CatalogRefresh::~CatalogRefresh() {
    if (window) DestroyWindow(window);
}

void CatalogRefresh::Refresh() {
    if (!window || reading || (read && GetTickCount64() - read < 60000)) return;
    reading = true;
    HWND target = window;
    background::Run("CatalogRefresh.Refresh", [target] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto* found = new std::vector<InstalledApp>(catalog::Read());
        if (SUCCEEDED(ready)) CoUninitialize();
        if (!PostMessageW(target, kRead, 0, reinterpret_cast<LPARAM>(found))) delete found;
    });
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

void CatalogRefresh::Apply() {
    std::vector<std::pair<std::wstring, std::wstring>> rows;
    std::vector<data::AppRef> installed;
    for (const auto& app : apps) {
        rows.emplace_back(app.name, app.appId);
        data::AppRef ref{app.appId, app.name, app.appId, L"", L""};
        // Catalog.Read: a desktop app named by its path starts that file.
        if (app.appId.size() > 3 && app.appId[1] == L':' && GetFileAttributesW(app.appId.c_str()) != INVALID_FILE_ATTRIBUTES) ref.target = ref.executable = app.appId;
        installed.push_back(std::move(ref));
    }
    bool wrote = data::SaveCatalog(rows);
    wrote = data::ReconcileAppScreen(installed) || wrote;
    if (Setting("GroupAppsByStartMenu")) wrote = Group(true, true) || wrote;
    if (Setting("AutoFolderApps")) wrote = Group(false, true) || wrote;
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
    if (message == kRead) {
        std::unique_ptr<std::vector<InstalledApp>> found(reinterpret_cast<std::vector<InstalledApp>*>(l));
        auto* self = reinterpret_cast<CatalogRefresh*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self) {
            self->reading = false;
            self->read = GetTickCount64();
            if (!found->empty()) {
                self->apps = std::move(*found);
                self->Apply();
            }
        }
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

}  // namespace otb
