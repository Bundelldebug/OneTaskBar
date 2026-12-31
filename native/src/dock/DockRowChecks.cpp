#include "dock/Dock.h"

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <atomic>
#include <fstream>
#include <thread>
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "launcher/FolderPanel.h"
#include "launcher/GroupPanel.h"
#include "ui/AccessChecks.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "core/CheckPart.h"
#include "gfx/ProbeScreen.h"

namespace otb {
// What the screen shows where a window is.
static std::vector<UINT32> ScreenOf(HWND window, SIZE& size) {
    RECT at{};
    GetWindowRect(window, &at);
    size = {at.right - at.left, at.bottom - at.top};
    std::vector<UINT32> pixels(size_t(size.cx) * size_t(size.cy));
    HDC screen = probe_screen::Read(), copy = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, size.cx, size.cy);
    HGDIOBJ before = SelectObject(copy, bitmap);
    BitBlt(copy, 0, 0, size.cx, size.cy, screen, at.left, at.top, SRCCOPY);
    SelectObject(copy, before);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    GetDIBits(copy, bitmap, 0, UINT(size.cy), pixels.data(), &info, DIB_RGB_COLORS);
    DeleteObject(bitmap);
    DeleteDC(copy);
    ReleaseDC(nullptr, screen);
    return pixels;
}

// The running bar is drawn cell by cell; everything else of the dock has to stay as the whole picture had it.
void Dock::CheckLoadingParts(auto& check, auto& pump, auto& dock) {
    if (dock.items.size() < 3) return check(L"Dock fixture has neighbours for the running bar", false);
    const auto key = dock.items[1].pin.key;
    dock.launching[key] = {GetTickCount64(), std::make_shared<std::atomic_bool>(false)};
    dock.DrawApps();
    FrameClock::Instance().Stop(&dock.loadingTimer);
    pump(150);
    SIZE size{}, after{};
    const auto whole = ScreenOf(dock.apps.Handle(), size);
    bool drawn = true;
    // The bar runs there and back, so at one later moment it can stand where it stood: a moment on the way counts too.
    std::vector<UINT32> way;
    for (int i = 0; i < 6; ++i) {
        drawn = dock.DrawLoadingParts() && drawn;
        pump(40);
        if (i == 2) pump(100), way = ScreenOf(dock.apps.Handle(), after);
    }
    pump(100);
    const auto parts = ScreenOf(dock.apps.Handle(), after);
    const float scale = dock.apps.Scale();
    const D2D1_RECT_F bar = dock.AppRect(D2D1::RectF(dock.ItemX(1), 35, dock.ItemX(1) + dock.pitch, 44));
    int other = 0, moved = 0;
    for (size_t i = 0; i < whole.size() && i < parts.size(); ++i) {
        const float x = (float(i % size_t(size.cx)) + .5f) / scale, y = (float(i / size_t(size.cx)) + .5f) / scale;
        int most = 0;
        for (int shift : {0, 8, 16})
            for (const std::vector<UINT32>* later : {static_cast<const std::vector<UINT32>*>(&way), &parts})
                if (i < later->size()) most = std::max(most, std::abs(int(whole[i] >> shift & 255) - int((*later)[i] >> shift & 255)));
        if (most <= 6) continue;
        ++(x >= bar.left && x < bar.right && y >= bar.top && y < bar.bottom ? moved : other);
    }
    Log("dock-row", "running bar: " + std::to_string(moved) + " pixels of it changed, " + std::to_string(other) + " elsewhere");
    check(L"The running bar alone is drawn again and moves", drawn && moved > 0);
    check(L"The rest of the dock stays as it was", other == 0 && size.cx == after.cx && size.cy == after.cy);
    dock.launching.clear();
    dock.DrawApps();
    check(L"Without a running bar no part is drawn", !dock.DrawLoadingParts());
}

// Names beside the icons: a button for every window, together again when it gets tight, and nothing left of it after.
void Dock::CheckLabels(auto& check, auto& pump, auto& dock) {
    const auto keptAll = dock.all;
    if (keptAll.size() < 3) return check(L"Dock fixture has apps for the names", false);
    HWND own[4]{};
    const wchar_t* const titles[] = {L"보고서 초안 - 메모장", L"A very long window title that cannot fit in its button at all", L"받은 편지함", L"설정"};
    for (int i = 0; i < 4; ++i)
        own[i] = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", titles[i], WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    dock.all.resize(3);
    for (auto& item : dock.all) item.windows.clear(), item.pinned = true;
    dock.all[0].windows = {own[0], own[1], own[2]};
    dock.all[1].windows = {own[3]};
    dock.foreground = own[1];
    dock.combine = 1;
    dock.Layout();
    dock.DrawApps();
    pump(900);
    const bool apart = dock.items.size() == 5 && dock.items[0].width > dock.pitch && dock.items[4].width == 0 && !dock.items[0].further && dock.items[1].further;
    check(L"Every window has a button with its name", apart);
    if (apart) {
        bool found = true;
        for (size_t i = 0; i < dock.items.size(); ++i) {
            const float at = dock.ItemX(i), to = at + dock.ItemWidth(i);
            found = found && dock.HitItem(int((at + 1) * dock.apps.Scale() + 1)) == int(i) && dock.HitItem(int((to - 1) * dock.apps.Scale())) == int(i);
        }
        check(L"A press on either end of a button reaches it", found);
        check(L"The row is as wide as its buttons", std::abs(dock.appsWidth - (dock.ItemX(4) + dock.pitch + 22)) < .5f);
        check(L"Windows of one app are pressed and shown apart", dock.PressKey(0) != dock.PressKey(1) && dock.PressKey(1) != dock.PressKey(2));
        const auto first = dock.items[0].windows, third = dock.items[2].windows;
        std::swap(dock.all[0].windows[0], dock.all[0].windows[2]);
        dock.Layout();
        check(L"A window that comes forward keeps its place", dock.items[0].windows == first && dock.items[2].windows == third);
        SetWindowTextW(own[2], L"받은 편지함 (3)");
        check(L"A new title is noticed", dock.AppSignalsChanged());
        dock.DrawApps();
        check(L"and then drawn once", !dock.AppSignalsChanged());
        SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-names.png");
        // Moving the second app before the first takes all three windows of the first along.
        dock.dragKey = dock.all[1].pin.key;
        DockDrop drop;
        drop.inside = true;
        drop.target = dock.all[0].pin.key;
        const auto order = dock.Arranged(drop);
        check(L"Dragging moves an app with all its windows", order.size() == 3 && order[0].first == dock.all[1].pin.key && order[1].first == dock.all[0].pin.key);
        dock.dragKey.clear();
    }
    dock.SplitOverflow(dock.MinimumApps(2000) + 12 + dock.appFirst + 22 + 340);
    check(L"The app with the most windows goes together first", dock.items.size() == 3 && dock.items[0].windows.size() == 3 && dock.items[0].width > 0 && dock.hidden.empty());
    dock.SplitOverflow(dock.MinimumApps(2000) + 12 + dock.appFirst + 22 + 150);
    check(L"Only icons are left when names do not fit", dock.items.size() == 3 && dock.items[0].width == 0);
    dock.combine = 2;
    dock.SplitOverflow(dock.MinimumApps(2000) + 12 + dock.appFirst + 22 + 300);
    check(L"Kept apart, what does not fit goes behind the more key", !dock.hidden.empty() && dock.RowWidth(dock.items.size()) + dock.pitch <= 300.5f);
    dock.combine = 0;
    for (HWND window : own) DestroyWindow(window);
    dock.all = keptAll;
    dock.Layout();
    dock.DrawApps();
    check(L"Icons alone are back as they were", dock.items.empty() || dock.items[0].width == 0);
}

// Folders among the apps, on a folder of the check's own.
// A group of the first pinned apps: kept, shown, renamed and taken apart. None of its apps is started and no window moved.
void Dock::CheckFolderDrop(auto& check, auto& pump, auto& dock) {
    std::vector<Item> pins;
    for (const auto& item : dock.items)
        if (item.pinned && !item.further && PlaceOf(item.pin) == Place::None) pins.push_back(item);
    check(L"Drag fixture has three apps", pins.size() >= 3);
    if (pins.size() < 3) return;
    auto centre = [&](const Item& item) {
        auto r = dock.IconOnScreen(item);
        return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    };
    auto key = pins[1].pin.key;
    dock.dragKey = key;
    SendMessageW(dock.apps.Handle(), WM_MOUSEMOVE, 0, MAKELPARAM(20, 20));
    check(L"A pointer passing by without a started drag is ignored", !dock.ghost || !dock.ghost->Visible());
    const auto point = centre(pins[0]);
    auto edge = point;
    edge.x += LONG(16 * dock.apps.Scale());
    check(L"Edge keeps reordering", !dock.DropAt(edge).folder && dock.DropAt(edge).inside);
    check(L"Self drop cannot create folder", !dock.DropAt(centre(pins[1])).folder);
    auto drop = dock.DropAt(point);
    check(L"Drop on app centre creates folder", drop.folder && drop.target == pins[0].pin.key);
    if (!drop.folder) {
        dock.dragKey.clear();
        return;
    }
    dock.PreviewDrop(drop);
    pump(180);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\folder-target.png");
    dock.CommitPinDrop(false, key, drop, dock.Arranged(drop));
    auto folder = [&] {
        return std::find_if(dock.items.begin(), dock.items.end(), [](const Item& i) {
            return PlaceOf(i.pin) == Place::Group && groups::IsFolder(i.pin.target);
        });
    };
    check(L"Cancel preserves pins", folder() == dock.items.end());
    dock.dragKey = key;
    dock.CommitPinDrop(true, key, drop, dock.Arranged(drop));
    pump(550);
    groups::Forget();
    const auto entry = folder();
    check(L"Folder replaces target after reload", entry != dock.items.end() && entry == dock.items.begin());
    if (entry == dock.items.end()) return;
    const auto id = entry->pin.target;
    check(L"Folder shares launcher preview", groups::Of(id).preview.children.size() == 2);
    key = pins[2].pin.key;
    dock.dragKey = key;
    drop = dock.DropAt(centre(*entry));
    dock.CommitPinDrop(drop.folder, key, drop, dock.Arranged(drop));
    pump(650);
    groups::Forget();
    check(L"Drag adds to existing folder", drop.folder && groups::Of(id).apps.size() == 3);
    check(L"Moved apps no longer individually pinned", std::none_of(dock.all.begin(), dock.all.end(), [&](const Item& item) {
        return item.pinned && (item.pin.key == pins[0].pin.key || item.pin.key == pins[1].pin.key || item.pin.key == key);
    }));
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\folder-merged.png");
    StartTile bundle;
    bundle.name = L"작업";
    for (size_t i = 0; i < 2; ++i) {
        const auto& p = pins[i].pin;
        bundle.children.push_back({p.key, p.name, p.appId, p.target, p.executable, {}});
    }
    check(L"Launcher folder dropped on dock", Dock::PinTileAt(bundle, point));
    pump(400);
    check(L"Imported folder preserves name and two apps", std::any_of(dock.all.begin(), dock.all.end(), [&](const Item& p) {
        return groups::IsFolder(p.pin.target) && groups::Of(p.pin.target).name == bundle.name && groups::Of(p.pin.target).apps.size() == 2;
    }));
    check(L"Launcher app dropped on dock", Dock::PinTileAt(bundle.children.front(), point));
    check(L"Launcher pin copy survives reload", std::any_of(dock.all.begin(), dock.all.end(), [&](const Item& p) {
        return p.pinned && p.pin.key == pins[0].pin.key;
    }));
    pump(550);
    auto front = centre(dock.items.front());
    front.x -= LONG(8 * dock.apps.Scale());
    check(L"Launcher app dropped before the first icon", Dock::PinTileAt(bundle.children.back(), front));
    pump(550);
    check(L"New pin lands first", !dock.items.empty() && dock.items.front().pin.key == bundle.children.back().key);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\launcher-pinned.png");
}

void Dock::CheckGroups(auto& check, auto& pump, auto& dock) {
    std::vector<groups::App> some;
    for (const auto& item : dock.all)
        if (item.pinned && PlaceOf(item.pin) == Place::None && some.size() < 5) some.push_back({item.pin, L"none-" + std::to_wstring(some.size()) + L".exe"});
    const std::wstring id = groups::Save(L"", some);
    check(L"A group keeps its apps", !id.empty() && groups::Of(id).apps.size() == some.size() && !groups::Of(id).name.empty());
    if (id.empty()) return;
    dock.KeepGroup(id);
    const auto pinned = [&] { return std::find_if(dock.all.begin(), dock.all.end(), [](const Item& item) { return PlaceOf(item.pin) == Place::Group; }); };
    check(L"and stands among the pins", pinned() != dock.all.end() && pinned()->pin.name == groups::Of(id).name);
    const auto at = pinned() - dock.all.begin();
    LauncherPanel::KeepOnDeactivate(true);
    dock.ShowGroup(id, true);
    pump(1300);
    SaveProbeWindow(dock.group->Handle(), DataFolder() + L"\\group-panel.png");
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-group.png");
    check(L"A new group asks for its name", dock.group->name.Focused());
    for (wchar_t letter : std::wstring(L"Work")) SendMessageW(dock.group->Handle(), WM_CHAR, letter, 0);
    SendMessageW(dock.group->Handle(), WM_KEYDOWN, VK_RETURN, 0);
    pump(200);
    check(L"The name typed over is kept, and its place", groups::Of(id).name == L"Work" && pinned() != dock.all.end() && pinned()->pin.name == L"Work" && pinned() - dock.all.begin() == at);
    dock.group->Pressed(GroupPanel::kTakeOut);
    pump(200);
    check(L"One app can be taken out", groups::Of(id).apps.size() + 1 == some.size());
    dock.group->HideNow();
    while (!groups::Of(id).apps.empty()) dock.group->takeOut(id, 0);
    check(L"The last one goes with the group", pinned() == dock.all.end() && groups::Of(id).name.empty());
    if (some.size() >= 2) {
        const auto folder = groups::AddShortcut(L"", some[0].pin);
        const bool kept = !folder.empty() && groups::AddShortcut(folder, some[1].pin) == folder &&
            groups::AddShortcut(folder, some[0].pin).empty() && dock.KeepGroup(folder);
        groups::Forget();
        check(L"App folder keeps two distinct shortcuts across reload", kept && groups::Of(folder).apps.size() == 2);
        if (kept) {
            Item entry{};
            entry.pin = groups::PinOf(folder);
            dock.OpenPlace(entry);
            check(L"App folder begins unfolding", dock.group->Arrived() < 100);
            pump(1200);
            auto& panel = *dock.group;
            check(L"App folder opens a grid without launching a workspace", panel.Visible() && panel.folderMode && !panel.editing);
            check(L"App folder grid captured", SaveProbeWindow(panel.Handle(), DataFolder() + L"\\app-folder.png"));
            SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-app-folder.png");
            std::wstring launched;
            panel.launch = [&](const Pin& pin) { launched = pin.Identity(); };
            panel.Pressed(GroupPanel::kLaunch + 1);
            check(L"Only the chosen app launches", !launched.empty() && launched == some[1].pin.Identity());
            panel.HideNow();
            dock.ShowGroup(folder, false);
            pump(900);
            panel.Pressed(GroupPanel::kDone);
            pump(350);
            check(L"Editing exposes individual removals", panel.editing && SaveProbeWindow(panel.Handle(), DataFolder() + L"\\app-folder-edit.png"));
            panel.Pressed(GroupPanel::kTakeOut);
            check(L"One shortcut remains", groups::Of(folder).apps.size() == 1);
            panel.Pressed(GroupPanel::kTakeOut);
            panel.HideNow();
            check(L"Last removal unpins an empty app folder", groups::Of(folder).apps.empty() && pinned() == dock.all.end());
        }
    } else {
        check(L"Fixture supplies two launchers", false);
    }
    LauncherPanel::KeepOnDeactivate(false);
    dock.group.reset();
}

// A thin line after the second pin: narrow, nothing to press, and gone again.
void Dock::CheckDividers(auto& check, auto& pump, auto& dock) {
    const auto lines = [&] { return std::count_if(dock.all.begin(), dock.all.end(), [](const Item& item) { return PlaceOf(item.pin) == Place::Divider; }); };
    if (dock.items.size() < 4 || !dock.items[2].pinned) return check(L"The dock has pins to divide", false);
    const size_t stops = dock.Stops().size();
    const std::wstring second = dock.items[1].pin.key, third = dock.items[2].pin.key;
    const float before = dock.ItemX(2);
    dock.AddDivider(second);
    pump(700);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-divider.png");
    const bool placed = lines() == 1 && dock.items.size() > 3 && PlaceOf(dock.items[2].pin) == Place::Divider && dock.items[1].pin.key == second && dock.items[3].pin.key == third;
    check(L"A divider stands behind the app it was asked for", placed);
    if (!placed) return;
    check(L"It is narrow", std::abs(dock.ItemX(3) - before - 17) < .5f);
    check(L"The keyboard passes over it", dock.Stops().size() == stops);
    check(L"No name is shown for it", dock.LabelOf(dock.items[2]).empty());
    dock.AddDivider(third);
    check(L"A second one can be added", lines() == 2);
    for (const auto& item : std::vector<Item>(dock.all))
        if (PlaceOf(item.pin) == Place::Divider) data::SetDockPinned({item.pin.key, item.pin.name, L"", item.pin.target, L""}, false);
    dock.ReloadPins();
    pump(300);
    check(L"Taken out, the row is as before", lines() == 0 && std::abs(dock.ItemX(2) - before) < .5f && dock.items[2].pin.key == third);
}

// Auto-hide only while covered: a window of another process is put over the dock for a second and taken away again.
void Dock::CheckCover(auto& check, auto& pump, auto& dock) {
    const auto wait = [&](int most, auto until) {
        for (const ULONGLONG end = GetTickCount64() + most; GetTickCount64() < end && !until();) pump(50);
        return until();
    };
    dock.hideCovered = true;
    dock.SetAutoHide(true);
    pump(400);
    RECT at{};
    GetWindowRect(dock.apps.Handle(), &at);
    // Windows of whoever uses the PC may stand there already: then only what follows a cover can be looked at.
    const bool taken = dock.covered;
    if (!taken) {
        pump(1300);
        check(L"With no window over it the dock stays", !dock.away && dock.apps.Visible());
    } else {
        Log("cover", "the dock's place is taken by another window");
    }
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(self) + L"\" --cover-window=" + std::to_wstring(at.left + 20) + L"," + std::to_wstring(at.top - 60) + L",300,90";
    STARTUPINFOW start{sizeof(start)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &child)) {
        check(L"The covering window could be started", false);
    } else {
        // The pointer of whoever uses the PC may rest on the dock, which keeps it.
        const bool heard = wait(3000, [&] { return dock.covered; });
        check(L"A window put over it is heard of", heard);
        POINT pointer{};
        GetCursorPos(&pointer);
        RECT around = at;
        InflateRect(&around, 400, 60);
        if (!PtInRect(&around, pointer)) check(L"and the dock goes away", wait(1500, [&] { return dock.away; }));
        WaitForSingleObject(child.hProcess, 5000);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        if (!taken) check(L"The dock is back once the window has gone", wait(2000, [&] { return !dock.covered && !dock.away; }));
    }
    dock.hideCovered = false;
    dock.SetAutoHide(false);
    pump(400);
    check(L"Without auto-hide it is there again", !dock.away && !dock.covered && dock.apps.Visible());
}

// The dock by keyboard, and as a screen reader finds it. Nothing on it is pressed.
void Dock::CheckStops(auto& check, auto& pump, auto& dock) {
    const auto stops = dock.Stops();
    const size_t shown = size_t(std::count_if(stops.begin(), stops.end(), [&](const Stop& stop) { return stop.window == dock.apps.Handle(); }));
    check(L"Every app on the dock can be reached by keyboard", shown >= dock.items.size());
    check(L"and every part has a name", std::all_of(stops.begin(), stops.end(), [](const Stop& stop) { return !stop.name.empty(); }));
    if (stops.size() < 3) return;
    dock.stopAt = stops[1].id;
    dock.StepStop(1);
    check(L"The arrow goes on to the next part", dock.stopAt == stops[2].id);
    dock.StepStop(int(stops.size()) - 2);
    check(L"and from the last to the first", dock.stopAt == stops[0].id);
    dock.stopAt = stops[2].id;
    dock.DrawStops();
    pump(200);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-keyboard.png");
    auto heard = access::Listen(dock.apps.Handle(), L"", pump);
    RECT row{};
    GetWindowRect(dock.apps.Handle(), &row);
    // A pointer resting on the dock brings up an app's tip, a window of its own above the row.
    std::erase_if(heard.parts, [&](const auto& part) { return (part.second.top + part.second.bottom) / 2 < row.top; });
    check(L"A screen reader finds the same apps", heard.parts.size() == shown);
    check(L"and hears where the keyboard is", heard.focus);
    bool named = !heard.parts.empty(), inside = named;
    for (const auto& [name, at] : heard.parts) {
        named = named && !name.empty();
        inside = inside && at.right > at.left && at.left >= row.left - 2 && at.right <= row.right + 2;
    }
    check(L"with their names", named);
    check(L"and places", inside);
    dock.StopKey(WM_KEYDOWN, VK_ESCAPE);
    check(L"Escape takes the mark away", dock.stopAt == 0);
}

void Dock::CheckPlaces(auto& check, auto& pump, auto& dock) {
    namespace fs = std::filesystem;
    const fs::path home = fs::path(DataFolder()) / L"folder-check";
    fs::create_directories(home / L"사진 모음");
    for (int i = 1; i <= 26; ++i) std::ofstream(home / (L"문서 " + std::to_wstring(i) + (i % 3 ? L".txt" : L".html"))) << i;
    std::ofstream(home / L"사진 모음" / L"안쪽 파일.txt") << 1;
    const auto pinned = [&] { return size_t(std::count_if(dock.all.begin(), dock.all.end(), [](const Item& item) { return item.pinned; })); };
    const size_t before = pinned();
    const std::wstring second = before > 1 ? dock.all[1].pin.key : L"";
    check(L"The place before an app is found, its middle is not", dock.GapAt(int(dock.ItemX(1) * dock.apps.Scale())) == 1 && dock.GapAt(int((dock.ItemX(1) + dock.pitch / 2) * dock.apps.Scale())) == -1);
    dock.PinPaths({home.wstring(), (home / L"문서 1.txt").wstring()}, 1);
    const bool kept = pinned() == before + 2 && PlaceOf(dock.all[1].pin) == Place::Folder && PlaceOf(dock.all[2].pin) == Place::File && dock.all[3].pin.key == second;
    check(L"A folder and a file dropped between two apps are kept there", kept);
    if (kept) {
        dock.PinPaths({home.wstring()}, 0);
        check(L"Dropped again it only moves", pinned() == before + 2 && PlaceOf(dock.all[0].pin) == Place::Folder);
        dock.DropOver(-1, 2);
        dock.DrawApps();
        pump(200);
        SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-places.png");
        dock.DropOver(-1);
        LauncherPanel::KeepOnDeactivate(true);
        const Item item = dock.all[0];
        dock.OpenPlace(item);
        check(L"File folder begins unfolding", dock.folder->Arrived() < 100);
        pump(155);
        SaveProbeWindow(dock.folder->Handle(), DataFolder() + L"\\folder-opening.png");
        pump(1345);
        auto& panel = *dock.folder;
        check(L"The folder opens over its button with folders first", panel.Visible() && panel.entries.size() == 27 && panel.entries[0].folder && panel.entries[2].name == L"문서 2.txt");
        SaveProbeWindow(panel.Handle(), DataFolder() + L"\\folder-panel.png");
        RECT at{}, row{};
        GetWindowRect(panel.Handle(), &at);
        GetWindowRect(dock.apps.Handle(), &row);
        check(L"and stands clear of the dock", at.bottom <= row.top);
        panel.Key(VK_END);
        pump(400);
        check(L"The keyboard reaches the last file and brings it into view", panel.chosen == 26 && panel.offset.value > 0 && panel.offset.value <= panel.scrollMax + .5f);
        SaveProbeWindow(panel.Handle(), DataFolder() + L"\\folder-panel-end.png");
        panel.Key(VK_HOME);
        panel.Key(VK_RETURN);
        pump(500);
        check(L"Enter opens a folder in place", panel.path != panel.root && panel.entries.size() == 1);
        panel.Key(VK_BACK);
        pump(500);
        check(L"Backspace goes back to it", panel.path == panel.root && panel.chosen == 0);
        for (wchar_t letter : std::wstring(L"문서 2")) panel.Find(letter);
        check(L"Typing finds a name", panel.chosen == 2);
        SendMessageW(panel.Handle(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(panel.Handle(), WM_KEYDOWN, VK_TAB, 0);
        pump(200);
        SaveProbeWindow(panel.Handle(), DataFolder() + L"\\folder-panel-tab.png");
        check(L"Tab goes to the panel's buttons", panel.Keyed());
        const auto heard = access::Listen(panel.Handle(), L"사진 모음", pump);
        pump(500);
        check(L"A screen reader reads the folder", heard.parts.size() > 6 && std::none_of(heard.parts.begin(), heard.parts.end(), [](const auto& part) { return part.first.empty(); }));
        check(L"and opens one in it", heard.pressed && panel.path != panel.root);
        dock.OpenPlace(item);
        pump(700);
        check(L"The button closes it again", !panel.Visible());
        dock.folder.reset();
        LauncherPanel::KeepOnDeactivate(false);
        for (int i = 0; i < 2; ++i) {
            const auto place = std::find_if(dock.all.begin(), dock.all.end(), [](const Item& one) { return PlaceOf(one.pin) != Place::None; });
            const Pin pin = place->pin;
            if (data::SetDockPinned({pin.key, pin.name, L"", pin.target, L""}, false)) dock.ReloadPins();
        }
        check(L"Taken off, the row is as it was", pinned() == before);
    }
    fs::remove_all(home);
}

// A window that asks has a glow that goes up and down until it is brought forward or closed, however long that takes.
void Dock::CheckAttention(auto& check, auto& pump, auto& dock) {
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"One TaskBar attention test", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    if (dock.items.empty()) return;
    auto& owner = dock.items.front().windows;
    const auto before = owner;
    owner.push_back(window);
    dock.NoteFlash(window);
    check(L"A window that asks is remembered", dock.flashing.count(window) == 1);
    dock.DrawApps();
    int pictures = 0;
    dock.attentionDrawn = [&] { ++pictures; };
    pump(600);
    check(L"Its glow goes on by itself, twenty pictures a second", pictures >= 8);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-attention.png");
    dock.RefreshFlashingApps();
    pictures = 0;
    dock.PulseAttention();
    check(L"Looking at the signals does not end the glow", pictures == 1 && dock.flashing.count(window) == 1);
    owner = before;
    DestroyWindow(window);
    dock.RefreshFlashingApps();
    dock.PulseAttention();
    check(L"A closed window asks no more", dock.flashing.empty() && pictures == 1);
    dock.attentionDrawn = nullptr;
    dock.DrawApps();
}

void Dock::CheckPendingLaunch(auto& check, auto& dock) {
    // Exercise a synthetic app token without opening an app, or reading any user activity.
    if (!dock.items.empty()) {
        const auto k = dock.items.front().pin.key;
        auto failed = std::make_shared<std::atomic_bool>(false);
        dock.launching[k] = {GetTickCount64(), failed};
        dock.DrawApps();
        check(L"A pending dock launch starts the loading underline", dock.loadingTimer);
        failed->store(true);
        dock.DrawApps();
        check(L"Failed launches leave no stale underline or animation timer", !dock.launching.count(k) && !dock.loadingTimer);
        dock.launching[k] = {GetTickCount64()-6100, std::make_shared<std::atomic_bool>(false)};
        dock.DrawApps();
        check(L"Timed-out launches are retired without another press", !dock.launching.count(k));
    } else check(L"Dock fixture has a loading indicator target", false);
}

// A wide, a tall and a small window beside each other: a tile each, of the window's own shape and without margins.
void Dock::CheckPreviewShapes(auto& check, auto& pump, auto& previews, const RECT& button) {
    const auto window = [](int w, int h) {
        return CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"One TaskBar shape test", WS_POPUP | WS_CAPTION | WS_VISIBLE, 20, 20, w, h,
                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    };
    OutsideClick::ignored = previews.heldOpen = true;
    HWND wide = window(1200, 600), tall = window(420, 900), small = window(200, 150);
    previews.ShowNow(L"shapes", L"Shapes", {wide, tall, small}, button);
    pump(700);
    const auto fits = [](const auto& tile) {
        RECT client{};
        GetClientRect(tile.source, &client);
        const float w = tile.image.right - tile.image.left, h = tile.image.bottom - tile.image.top;
        const RECT& crop = tile.lastCrop;
        const float edge = 2 * client.right / w + 1;  // two pixels of the picture
        return tile.sourceSize.cx == client.right && tile.sourceSize.cy == client.bottom && std::abs(w * client.bottom - h * client.right) <= 2.f * client.right &&
               crop.left <= edge && crop.top <= edge && crop.right >= client.right - edge && crop.bottom >= client.bottom - edge && tile.lastOpacity == 255;
    };
    auto& tiles = previews.tiles;
    check(L"Every window has a tile of its own shape without margins", tiles.size() == 3 && std::all_of(tiles.begin(), tiles.end(), fits));
    check(L"Wide, tall and small windows differ in shape and size", tiles.size() == 3 && tiles[0].box.right - tiles[0].box.left > tiles[0].box.bottom - tiles[0].box.top &&
          tiles[1].box.right - tiles[1].box.left < tiles[1].box.bottom - tiles[1].box.top && tiles[2].box.bottom - tiles[2].box.top < tiles[1].box.bottom - tiles[1].box.top);
    check(L"The tiles stand apart inside the one plate", tiles.size() == 3 && tiles[2].box.right <= previews.plate.right && tiles[1].box.bottom <= previews.plate.bottom && tiles[1].box.left >= tiles[0].box.right + 7 && tiles[2].box.left >= tiles[1].box.right + 7);
    SaveProbeWindow(previews.Handle(), DataFolder() + L"\\dock-preview-shapes.png");
    SetWindowPos(wide, nullptr, 0, 0, 500, 900, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump(1300);
    check(L"A window resized meanwhile gets its new shape", tiles.size() == 3 && tiles[0].box.right - tiles[0].box.left < tiles[0].box.bottom - tiles[0].box.top && fits(tiles[0]));
    ShowWindow(tall, SW_SHOWMINNOACTIVE);
    pump(900);
    check(L"A minimised window keeps its shape", tiles.size() == 3 && tiles[1].box.right - tiles[1].box.left < tiles[1].box.bottom - tiles[1].box.top);
    previews.Close();
    // A tile pulled out of the popup is offered to the dock, and Escape lets it go.
    {
        int moves = 0, ends = 0;
        const auto kept = previews.pull;
        previews.pull = [&](HWND, POINT, WindowPreviews::Pull what) { ++(what == WindowPreviews::Pull::Move ? moves : ends); };
        previews.ShowNow(L"pull", L"Pull", {wide}, button);
        pump(500);
        const float s = previews.surface.Scale();
        const auto& box = tiles[0].image;
        const LPARAM on = MAKELPARAM(int((box.left + 30) * s), int((box.top + 30) * s));
        SendMessageW(previews.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, on);
        check(L"A press on a preview holds its window", previews.pulled == wide && !previews.pulling);
        previews.pulledFrom.x -= 500;
        SendMessageW(previews.Handle(), WM_MOUSEMOVE, MK_LBUTTON, on);
        check(L"Moved on, it is being pulled", previews.pulling && moves + ends == 1);
        SendMessageW(previews.Handle(), WM_HOTKEY, 0, 0);
        check(L"Escape ends it and keeps the popup", !previews.pulling && !previews.pulled && previews.Visible());
        previews.Close();
        previews.pull = kept;
    }
    // The window of what plays has the player's keys under its picture.
    const MediaSession::State* before = MediaSession::sample;
    static MediaSession::State track;
    track.active = track.playing = track.canPlay = track.canNext = true;
    track.title = L"Sample";
    track.version = 1;
    MediaSession::sample = &track;
    previews.probePlayer = true;
    previews.ShowNow(L"player", L"Player", {wide}, button);
    pump(700);
    const auto key = previews.PlayerKey(1);
    check(L"A player's preview has its keys inside the plate, below the picture", previews.player && !tiles.empty() && key.top >= tiles[0].box.bottom && key.bottom <= previews.plate.bottom);
    check(L"What the player cannot do is not offered", !previews.PlayerCan(0) && previews.PlayerCan(1) && previews.PlayerCan(2));
    SaveProbeWindow(previews.Handle(), DataFolder() + L"\\dock-preview-player.png");
    previews.Close();
    MediaSession::sample = before;
    previews.probePlayer = false;
    for (HWND h : {wide, tall, small}) DestroyWindow(h);
}

void Dock::PrepareMotionTiles(auto& check, auto& pump, auto& rect, HWND& one, HWND& two, HWND& three, auto& previews,
    MONITORINFO& info, LONG& cx) {
    RECT a{cx-150,info.rcWork.bottom-50,cx-100,info.rcWork.bottom-10}, b=a;
    OffsetRect(&b,155,0);
    previews.ShowNow(L"A",L"App A",{one},a);
    pump(650);
    RECT oldRect = rect(previews.Handle());
    previews.Enter(L"B",L"App B",{two,three},b);
    check(L"Neighbour hover reuses the open popup without hover delay", previews.Visible() && previews.shownKey == L"B" && previews.progress < 1 && !previews.ghosts.empty());
    pump(65);
    check(L"Incoming and outgoing apps overlap with intermediate opacity", previews.progress > 0 && previews.progress < 1 && !previews.tiles.empty() && previews.tiles[0].alpha > 0 && !previews.ghosts.empty() && previews.ghosts[0].alpha > 0);
    const auto clipped = [&](const auto& list) {
        for (const auto& tile : list)
            if (tile.lastOpacity && (tile.lastImage.left < 0 || tile.lastImage.right > std::lround(previews.width * previews.surface.Scale()))) return false;
        return true;
    };
    check(L"Incoming and outgoing DWM content stay inside the moving glass plate", clipped(previews.tiles) && clipped(previews.ghosts));
    SaveProbeWindow(previews.Handle(), DataFolder()+L"\\dock-preview-switch.png");
    previews.Enter(L"A",L"App A",{one},a);
    pump(400);
    RECT newRect = rect(previews.Handle());
    check(L"Interrupted transition returns to exact original anchor", EqualRect(&oldRect,&newRect) && previews.progress == 1 && previews.ghosts.empty() && !FrameClock::Instance().Running(&previews.morphKey));
    previews.Enter(L"B",L"App B",{two,three},b);
    pump(400);
    check(L"DWM thumbnails registered for owned sources", previews.tiles.size()==2 && previews.tiles[0].thumbnail && previews.tiles[1].thumbnail);
    if(previews.tiles.size()==2){
        const auto oldLeft = previews.tiles[1].box.left;
        previews.BeginClose(two);
        pump(42);
        check(L"Closing thumbnail fades before sending close", previews.closeFade > 0 && previews.closeFade < 1 && IsWindow(two));
        SaveProbeWindow(previews.Handle(),DataFolder()+L"\\dock-preview-close.png");
        pump(750);
        check(L"Closed thumbnail removed and surviving tile reflows", !IsWindow(two) && previews.tiles.size()==1 && previews.tiles[0].source==three && previews.tiles[0].box.left<oldLeft && previews.Visible());
        previews.BeginClose(three);
        pump(700);
        check(L"Last thumbnail fades out and leaves no popup or callback", !IsWindow(three) && !previews.Visible() && !FrameClock::Instance().Running(&previews.leaveKey));
    }
    previews.Close();
}

void Dock::CreateRowWindows(auto& check, auto& pump, auto& rect, auto& dock, RECT& newPlane, RECT& planeButton) {
    // Only our own fixture HWNDs are ever asked to close.
    auto fixture = [](const wchar_t* name) {
        HWND h = CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE, L"STATIC", name,
                                  WS_POPUP|WS_CAPTION|WS_VISIBLE, 40, 48, 220, 125, nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        return h;
    };
    HWND one = fixture(L"One TaskBar preview test A"), two = fixture(L"One TaskBar preview test B"), three = fixture(L"One TaskBar preview test C");
    check(L"Three owned preview sources created", one && two && three);
    if (one && !dock.items.empty()) {
        auto& windows = dock.items.front().windows;
        windows.push_back(one);
        SetWindowTextW(one, L"(7) One TaskBar fixture");
        dock.DrawApps();
        check(L"An unchanged badge and progress snapshot needs no redraw", !dock.AppSignalsChanged());
        SetWindowTextW(one, L"(8) One TaskBar fixture");
        check(L"A changed title badge wakes the app row", dock.AppSignalsChanged());
        dock.DrawApps();
        check(L"Badge redraw stores the newly painted snapshot", !dock.AppSignalsChanged());
        windows.pop_back();
        dock.DrawApps();
    }
    if (one && two && three) {
        auto& p = dock.previews;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromWindow(dock.apps.Handle(),MONITOR_DEFAULTTONEAREST),&info);
        LONG cx = (info.rcWork.left + info.rcWork.right)/2;
        CheckPreviewShapes(check, pump, p, RECT{cx - 25, info.rcWork.bottom - 50, cx + 25, info.rcWork.bottom - 10});
        PrepareMotionTiles(check, pump, rect, one, two, three, p, info, cx);
    }
    for(HWND h : {one,two,three}) if(IsWindow(h)) DestroyWindow(h);
    data::SetPreference("Animations", false);
    style::Reload();
    dock.MoveRow(newPlane, planeButton, false);
    const auto disabled = rect(dock.apps.Handle());
    check(L"Disabled motion settles immediately", EqualRect(&newPlane, &disabled) && !FrameClock::Instance().Running(&dock.rowKey));
}

void Dock::PumpRowMotion(const ULONGLONG& end) {
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(3);
    } while (GetTickCount64() < end);
}

bool Dock::FinishRowReport(bool& passed, auto& checks) {
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dock-row-motion.json") << report.Serialize();
    return passed;
}

void Dock::CheckAppPositions(auto& dock) {
    // The fixture owns its requested row bounds; live shell refresh must not retarget them while it measures motion.
    DeregisterShellHookWindow(dock.apps.Handle());
    MSG pending{};
    while (PeekMessageW(&pending, dock.apps.Handle(), dock.shellHook, dock.shellHook, PM_REMOVE)) {}
    while (PeekMessageW(&pending, dock.apps.Handle(), WM_APP + 41, WM_APP + 41, PM_REMOVE)) {}
    dock.SetAutoHide(false);
}

void Dock::RestoreRowSettings(auto& original) {
    data::Load(L"settings.json", original);
    auto settings = original;
    settings.Set("DockFolderNewest", Json::Of(false));
    settings.Set("DexDesktop", Json::Of(false));
    settings.Set("DockEdge", Json::Of(3.0));
    settings.Set("DockAlignLeft", Json::Of(false));
    settings.Set("Animations", Json::Of(true));
    data::Save(L"settings.json", settings);
    style::Reload();
}

void Dock::CheckLeftAlignedResize(auto& check, auto& pump, auto& rect, auto& dock, RECT& longer, RECT& newPlane,
    RECT& planeButton) {
    // Left-aligned rows keep their start and leading edge fixed as the tail grows.
    longer = newPlane;
    longer.right += 100;
    dock.MoveRow(longer, planeButton, false);
    pump(90);
    const auto left = rect(dock.apps.Handle()), leftButton = rect(dock.start.Handle());
    check(L"Left-aligned leading edge stays fixed", left.left == newPlane.left && EqualRect(&leftButton, &planeButton));
    pump(900);
}

void Dock::CheckInterruptedResize(auto& check, auto& pump, auto& rect, auto& dock, const RECT& during, RECT& shorter,
    RECT& shorterButton) {
    shorter.left += 30;
    shorter.right -= 30;
    OffsetRect(&shorterButton, 30, 0);
    dock.MoveRow(shorter, shorterButton, false);
    const auto reversed = rect(dock.apps.Handle());
    check(L"Interrupted resize keeps current position", EqualRect(&during, &reversed));
    pump(900);
    const auto settled = rect(dock.apps.Handle());
    check(L"Reverse resize settles at exact target", EqualRect(&shorter, &settled));
}

void Dock::CheckButtonMovement(auto& check, auto& rect, auto& dock, const RECT& base, RECT& longer, RECT& movedButton) {
    longer.left -= 60;
    longer.right += 60;
    OffsetRect(&movedButton, -60, 0);
    dock.MoveRow(longer, movedButton, false);
    const auto requested = rect(dock.apps.Handle());
    check(L"Length change begins from current geometry", EqualRect(&base, &requested));
}

void Dock::CheckWidthGrowth(auto& check, auto& rect, auto& dock, const RECT& base, const RECT& button, RECT& longer,
    const RECT& during) {
    check(L"Width grows through actual intermediate window bounds", during.right - during.left > base.right - base.left && during.right - during.left < longer.right - longer.left);
    check(L"Rounded plate follows visible width", std::abs(dock.rowExtent * dock.apps.Scale() - (during.right - during.left)) < 1);
    const auto duringButton = rect(dock.start.Handle());
    check(L"Start button moves with leading edge", during.left - duringButton.right == base.left - button.right);
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-row-growing.png");
}

void Dock::CheckSettledRow(auto& check, auto& pump, auto& rect) {
    Dock dock(false);
    CheckAppPositions(dock);
    const auto base = rect(dock.apps.Handle());
    const auto button = rect(dock.start.Handle());
    RECT longer = base, movedButton = button;
    CheckButtonMovement(check, rect, dock, base, longer, movedButton);
    pump(90);
    const auto during = rect(dock.apps.Handle());
    CheckWidthGrowth(check, rect, dock, base, button, longer, during);
    RECT shorter = base, shorterButton = button;
    CheckInterruptedResize(check, pump, rect, dock, during, shorter, shorterButton);
    check(L"Settled resize retires its frame callback", !FrameClock::Instance().Running(&dock.rowKey));
    SaveProbeWindow(dock.apps.Handle(), DataFolder() + L"\\dock-row-settled.png");
    dock.MoveRow(shorter, shorterButton, false);
    check(L"Unchanged layout does not restart animation", !FrameClock::Instance().Running(&dock.rowKey));
    dock.MoveRow(longer, movedButton, false);
    pump(50);
    dock.Conceal(true, false);
    check(L"Conceal settles and releases animation", !FrameClock::Instance().Running(&dock.rowKey));
    dock.Conceal(false, false);
    RECT newPlane = shorter, planeButton = shorterButton;
    OffsetRect(&newPlane, 0, -80);
    OffsetRect(&planeButton, 0, -80);
    dock.MoveRow(newPlane, planeButton, false);
    const auto plane = rect(dock.apps.Handle());
    check(L"Different edge plane settles without cross-screen motion", EqualRect(&newPlane, &plane) && !FrameClock::Instance().Running(&dock.rowKey));
    CheckLeftAlignedResize(check, pump, rect, dock, longer, newPlane, planeButton);
    CheckPendingLaunch(check, dock);
    if (check_part::Screen()) CheckLoadingParts(check, pump, dock);
    if (!check_part::Rest()) return;
    CheckAttention(check, pump, dock);
    CheckLabels(check, pump, dock);
    CheckPlaces(check, pump, dock);
    CheckGroups(check, pump, dock);
    CheckCover(check, pump, dock);
    CheckDividers(check, pump, dock);
    // An app whose last window has gone is offered again, and no longer once it runs.
    {
        const auto kept = dock.all;
        HWND own = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"closed test", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        Item app;
        app.pin.key = app.pin.name = app.pin.appId = L"One.TaskBar.Closed";
        app.pinned = false;
        app.windows = {own};
        dock.all.push_back(app);
        dock.closedApps.clear();
        dock.NoteClosed(kept);
        check(L"An app out of sight is not closed", dock.closedApps.empty());
        DestroyWindow(own);
        dock.NoteClosed(kept);
        check(L"An app whose window was closed is kept to be opened again", dock.closedApps.size() == 1 && dock.Closed().empty());
        dock.all = kept;
        check(L"and offered once it no longer runs", dock.Closed().size() == 1);
        dock.closedApps.clear();
    }
    CheckFolderDrop(check, pump, dock);
    CheckStops(check, pump, dock);

    CreateRowWindows(check, pump, rect, dock, newPlane, planeButton);
}

bool Dock::CheckRowMotion() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array(), original;
    RestoreRowSettings(original);
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto pump = [](DWORD duration) {
        const auto end = GetTickCount64() + duration;
        PumpRowMotion(end);
    };
    auto rect = [](HWND window) { RECT box{}; GetWindowRect(window, &box); return box; };
    {
        CheckSettledRow(check, pump, rect);
    }
    data::Save(L"settings.json", original);
    return FinishRowReport(passed, checks);
}
}  // namespace otb
