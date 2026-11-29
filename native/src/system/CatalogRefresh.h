#pragma once
#include <windows.h>

#include <functional>
#include <memory>
#include <vector>

#include "system/AppCatalog.h"

namespace otb {

// Keeps Data\apps.json and the app screen (apps-layout.json) in step with the installed apps, as the C# app does on its
// own: the list is read on a worker thread at start and when the app screen opens (at most once a minute), and the
// files are written on the UI thread, only while the C# app is not running. The app screen's Windows and automatic
// folders (GroupAppsByStartMenu, AutoFolderApps) are applied with it.
class CatalogRefresh {
public:
    CatalogRefresh();
    ~CatalogRefresh();
    CatalogRefresh(const CatalogRefresh&) = delete;
    CatalogRefresh& operator=(const CatalogRefresh&) = delete;
    void Refresh();
    // A folder setting changed: gathers or dissolves those folders now.
    void ApplySetting(const char* key);
    // The files changed.
    std::function<void()> changed;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l);
    void Apply();
    bool Group(bool windows, bool enabled);

    HWND window = nullptr;
    std::vector<InstalledApp> apps;
    ULONGLONG read = 0;
    bool reading = false;
};

}  // namespace otb
