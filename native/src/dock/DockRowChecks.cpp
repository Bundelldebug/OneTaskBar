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
#include "system/AutomationClient.h"
#include "ui/Access.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

namespace otb {
// What the screen shows where a window is.
static std::vector<UINT32> ScreenOf(HWND window, SIZE& size) {
    RECT at{};
    GetWindowRect(window, &at);
    size = {at.right - at.left, at.bottom - at.top};
    std::vector<UINT32> pixels(size_t(size.cx) * size_t(size.cy));
    HDC screen = GetDC(nullptr), copy = CreateCompatibleDC(screen);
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
    KillTimer(dock.apps.Handle(), 0x6181);
    pump(150);
    SIZE size{}, after{};
    const auto whole = ScreenOf(dock.apps.Handle(), size);
    bool drawn = true;
    for (int i = 0; i < 6; ++i) {
        drawn = dock.DrawLoadingParts() && drawn;
        pump(40);
    }
    pump(100);
    const auto parts = ScreenOf(dock.apps.Handle(), after);
    const float scale = dock.apps.Scale();
    const D2D1_RECT_F bar = dock.AppRect(D2D1::RectF(dock.ItemX(1), 35, dock.ItemX(1) + dock.pitch, 44));
    int other = 0, moved = 0;
    for (size_t i = 0; i < whole.size() && i < parts.size(); ++i) {
        const float x = (float(i % size_t(size.cx)) + .5f) / scale, y = (float(i / size_t(size.cx)) + .5f) / scale;
        int most = 0;
        for (int shift : {0, 8, 16}) most = std::max(most, std::abs(int(whole[i] >> shift & 255) - int(parts[i] >> shift & 255)));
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
namespace {
// What a screen reader gets from a window, asked from another thread as another program would. With `press` the part of
// that name is pressed too.
struct Heard {
    std::vector<std::pair<std::wstring, RECT>> parts;
    bool pressed = false, focus = false;
};
Heard Listen(HWND window, const std::wstring& press, auto& pump) {
    Heard heard;
    std::atomic_bool done{false};
    std::thread reader([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            auto client = CreateAutomationClient();
            Com<IUIAutomationElement> root;
            Com<IUIAutomationCondition> every;
            Com<IUIAutomationElementArray> found;
            Com<IUIAutomationInvokePattern> invoke;  // pressed when all is read: the window shows other parts then
            int count = 0;
            if (client && SUCCEEDED(client->ElementFromHandle(window, root.Put())) && root && SUCCEEDED(client->CreateTrueCondition(every.Put())) &&
                SUCCEEDED(root->FindAll(TreeScope_Children, every.Get(), found.Put())) && found) found->get_Length(&count);
            for (int i = 0; i < count; ++i) {
                Com<IUIAutomationElement> one;
                found->GetElement(i, one.Put());
                BSTR name = nullptr;
                RECT at{};
                BOOL focused = FALSE;
                if (!one || FAILED(one->get_CurrentName(&name))) continue;
                one->get_CurrentBoundingRectangle(&at);
                one->get_CurrentHasKeyboardFocus(&focused);
                heard.focus |= focused != FALSE;
                heard.parts.emplace_back(name ? name : L"", at);
                SysFreeString(name);
                if (!press.empty() && heard.parts.back().first == press)
                    one->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid());
            }
            if (invoke) heard.pressed = SUCCEEDED(invoke->Invoke());
        }
        CoUninitialize();
        done = true;
    });
    for (int i = 0; i < 100 && !done; ++i) pump(50);
    reader.join();
    std::string names;
    for (const auto& [name, at] : heard.parts) names += Narrow(name) + " [" + std::to_string(at.left) + "," + std::to_string(at.top) + " " + std::to_string(at.right - at.left) + "x" + std::to_string(at.bottom - at.top) + "] | ";
    Log("access", (std::to_string(heard.parts.size()) + (heard.focus ? " focus " : " ") + names).c_str());
    return heard;
}
}  // namespace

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
    const auto heard = Listen(dock.apps.Handle(), L"", pump);
    check(L"A screen reader finds the same apps", heard.parts.size() == shown);
    check(L"and hears where the keyboard is", heard.focus);
    RECT row{};
    GetWindowRect(dock.apps.Handle(), &row);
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
        pump(1500);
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
        const auto heard = Listen(panel.Handle(), L"사진 모음", pump);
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

// A window that asks glows up and down for ten seconds and then stays lit without being drawn again and again.
void Dock::CheckAttentionRests(auto& check, auto& dock) {
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"One TaskBar attention test", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    dock.flashing.insert(window);
    dock.attentionAt = GetTickCount64();
    dock.attentionPulse = true;
    dock.RefreshFlashingApps();
    check(L"A window that asks glows up and down", dock.attentionPulse);
    dock.attentionAt = GetTickCount64() - 10100;
    dock.RefreshFlashingApps();
    check(L"After ten seconds its glow rests and stays", !dock.attentionPulse && dock.flashing.count(window) == 1);
    DestroyWindow(window);
    dock.RefreshFlashingApps();
    check(L"A closed window asks no more", dock.flashing.empty());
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
    CheckLoadingParts(check, pump, dock);
    CheckAttentionRests(check, dock);
    CheckLabels(check, pump, dock);
    CheckPlaces(check, pump, dock);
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
