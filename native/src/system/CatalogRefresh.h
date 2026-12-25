#pragma once
#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "system/AppCatalog.h"

namespace otb {

// Keeps Data\apps.json and the app screen (apps-layout.json) in step with the installed apps, as the C# app does on its
// own: the list is read on a worker thread at start, on shell app/shortcut changes, and when the app screen or search
// opens, and the files are written on the UI thread, only while the C# app is not running. The app screen's Windows
// and automatic folders (GroupAppsByStartMenu, AutoFolderApps) are applied with it.
class CatalogRefresh {
public:
    CatalogRefresh();
    ~CatalogRefresh();
    CatalogRefresh(const CatalogRefresh&) = delete;
    CatalogRefresh& operator=(const CatalogRefresh&) = delete;
    void Refresh(bool force = false);
    // Thread-safe: posts a coalesced forced refresh to the UI thread and invalidates any supplied icon sources there.
    void ScheduleRefresh(const std::vector<std::wstring>& invalidateSources = {});
    // A folder setting changed: gathers or dissolves those folders now.
    void ApplySetting(const char* key);
    // The files changed.
    std::function<void()> changed;
    // App icons were marked stale and should be repainted on open surfaces.
    std::function<void()> iconsChanged;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    void WatchShell();
    void UnwatchShell();
    void Apply();
    void InvalidateDiff();
    bool Group(bool windows, bool enabled);

    HWND window = nullptr;
    ULONG shellWatch = 0;
    std::vector<InstalledApp> apps;
    std::map<std::wstring, std::pair<std::wstring, std::wstring>> previousApps;
    std::mutex pendingLock;
    std::vector<std::wstring> pendingInvalidations;
    std::vector<std::pair<std::wstring, std::wstring>> previousRows;
    bool unchanged = false;  // the last read found the list as it was
    ULONGLONG read = 0;
    bool reading = false;
    bool pendingForce = false;
};

}  // namespace otb
