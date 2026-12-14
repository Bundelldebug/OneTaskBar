#include "dock/DockDisplays.h"

#include <filesystem>
#include <fstream>

#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
void DockDisplays::CheckReservationReuse(auto& check, int& removed, int& added, int& positioned, RECT& approved, auto& dock,
    RECT& changed) {
    changed.right += 100;
    check(L"Same handle with changed display bounds invalidates reservation", dock.NeedsReservation(68, changed));
    dock.reservedBounds = changed;
    dock.Reserve(68);
    check(L"Changed bounds retire the old registration before replacing it", removed == 1 && added == 2 && positioned == 2);
    for (UINT edge : {ABE_TOP, ABE_LEFT, ABE_RIGHT, ABE_BOTTOM}) {
        dock.reservedSide = edge;
        dock.Reserve(68);
        const int thickness = edge == ABE_TOP || edge == ABE_BOTTOM ? approved.bottom - approved.top : approved.right - approved.left;
        check(L"Every dock edge holds only its requested thickness", thickness == 68);
    }
    dock.replace = true;
    dock.Layout();
    const int beforePosition = positioned;
    LRESULT result = 0;
    dock.AppsMessage(Dock::kAppbarMessage, ABN_POSCHANGED, 0, result);
    check(L"Position notification renegotiates even when height is unchanged", positioned == beforePosition + 1 && !dock.bandDirty);
    dock.AppsMessage(WM_DISPLAYCHANGE, 0, 0, result);
    dock.AppsMessage(WM_DISPLAYCHANGE, 0, 0, result);
    MSG next{}, duplicate{};
    const bool queued = PeekMessageW(&next, dock.apps.Handle(), Dock::kDisplayReflowMessage, Dock::kDisplayReflowMessage, PM_REMOVE) != FALSE;
    check(L"Display change storms coalesce into one owned reflow", queued && !PeekMessageW(&duplicate, dock.apps.Handle(), Dock::kDisplayReflowMessage, Dock::kDisplayReflowMessage, PM_REMOVE));
    const int beforeRemove = removed, beforeAdd = added;
    if (queued) dock.AppsMessage(next.message, next.wParam, next.lParam, result);
    check(L"Display change retires old work area before current-screen negotiation", removed == beforeRemove + 1 && added == beforeAdd + 1 && !dock.displayReflowPosted);
    dock.AppsMessage(WM_DPICHANGED, 0, 0, result);
    const bool dpiQueued = PeekMessageW(&next, dock.apps.Handle(), Dock::kDisplayReflowMessage, Dock::kDisplayReflowMessage, PM_REMOVE) != FALSE;
    check(L"DPI callback defers reflow until surface placement finishes", dpiQueued && dock.displayReflowPosted);
    if (dpiQueued) dock.AppsMessage(next.message, next.wParam, next.lParam, result);
    dock.displayApps = false;
    dock.Reserve(68);
    check(L"Component-only hosts release their work-area reservation", !dock.appbar && dock.reservedBand == 0);
    dock.displayApps = true;
    dock.Reserve(68);
    check(L"Re-enabled app host acquires one clean reservation", dock.appbar && dock.reservedBand == 68);
    dock.replace = false;
}

void DockDisplays::CheckRegistrationCount(auto& check) {
    style::Reload();
    int added = 0, removed = 0, positioned = 0, queried = 0;
    RECT approved{};
    {
        Dock dock(false);
        dock.behindDock = false;
        dock.autoHide = false;
        dock.appbarProbe = [&](DWORD command, APPBARDATA* data) -> UINT_PTR {
            if (command == ABM_NEW) ++added;
            if (command == ABM_REMOVE) ++removed;
            if (command == ABM_QUERYPOS) {
                ++queried;
                // Reentrant shell notifications must not nest another negotiation or grow the reservation.
                LRESULT result = 0;
                dock.AppsMessage(Dock::kAppbarMessage, ABN_POSCHANGED, 0, result);
                dock.Reserve(999);
            }
            if (command == ABM_SETPOS) {
                ++positioned;
                approved = data->rc;
            }
            return 1;
        };
        dock.reservedMonitor = dock.Monitor();
        dock.Reserve(68);
        check(L"One registration and negotiation despite reentrant notifications", added == 1 && queried == 1 && positioned == 1 && dock.reservedBand == 68 && !dock.reservingBand);
        check(L"Bottom reservation is exactly the requested thickness", approved.bottom - approved.top == 68);
        check(L"Unchanged rectangle and height need no renegotiation", !dock.NeedsReservation(68, dock.reservedBounds));
        RECT changed = dock.reservedBounds;
        CheckReservationReuse(check, removed, added, positioned, approved, dock, changed);
    }
    check(L"Retiring owner unregisters its reservation", removed == added);
}

bool DockDisplays::CheckWorkArea() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    Json original;
    data::Load(L"settings.json", original);
    Json fixture = original;
    fixture.Set("DexDesktop", Json::Of(false));
    fixture.Set("DockEdge", Json::Of(3.0));
    check(L"Copied bottom-dock settings saved", data::Save(L"settings.json", fixture));
    CheckRegistrationCount(check);
    check(L"Copied settings restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Real owned Dock and injected shell callbacks; no system work-area, display, appbar registration or global input changed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"work-area.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
