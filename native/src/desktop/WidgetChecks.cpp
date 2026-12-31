// --widgets-test: the default arrangement, every widget kind, a selection rectangle, a group move and drop, the arrival
// motion, the gallery and the app list, on a copy of the data (ONETASKBAR_DATA_FOLDER). The widgets are made beside the
// installed app's own and no input is sent; pictures go to the given folder.
#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetCatalog.h"
#include "desktop/WidgetHost.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/GlassMenu.h"
#include "core/CheckPart.h"

namespace otb {

namespace {

void Pump(int milliseconds) {
    ULONGLONG end = GetTickCount64() + ULONGLONG(milliseconds);
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active()) {
            FrameClock::Instance().Tick();
            DwmFlush();
        } else {
            Sleep(10);
        }
    }
}

Json Row(const std::wstring& id) {
    Json file;
    data::Load(L"desktop-widgets.json", file);
    for (const auto& item : file.Items())
        if (item["Id"].String() == id) return item;
    return Json();
}

double ProcessSeconds() {
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto seconds = [](const FILETIME& time) { return (ULONGLONG(time.dwHighDateTime) << 32 | time.dwLowDateTime) / 1e7; };
    return seconds(kernel) + seconds(user);
}

// The processor time of `milliseconds` of the widgets' own timers, waiting on messages as the app does.
double Resting(int milliseconds) {
    ULONGLONG end = GetTickCount64() + ULONGLONG(milliseconds);
    double before = ProcessSeconds();
    for (ULONGLONG now = GetTickCount64(); now < end; now = GetTickCount64()) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(end - now), QS_ALLINPUT);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
    return ProcessSeconds() - before;
}

}  // namespace

void DesktopWidgets::RecordWidgetCost() {
    // Cost: the time of one drawing of each kind, then the processor time of thirty quiet seconds with all shown.
    LARGE_INTEGER frequency, from, to;
    QueryPerformanceFrequency(&frequency);
    for (const auto& widget : widgets) {
        double before = ProcessSeconds();
        QueryPerformanceCounter(&from);
        for (int i = 0; i < 20; ++i) Paint(*widget);
        QueryPerformanceCounter(&to);
        char line[96];
        snprintf(line, sizeof(line), " paint %.2f ms, cpu %.2f ms", (to.QuadPart - from.QuadPart) * 50.0 / frequency.QuadPart, (ProcessSeconds() - before) * 50);
        Log("widgets-cost", Narrow(widget->tile.family) + line);
    }
    auto drawn = [&](const char* when) {
        std::string counts = when;
        for (const auto& widget : widgets) {
            if (widget->painted) counts += " " + Narrow(widget->tile.family) + "=" + std::to_string(widget->painted);
            widget->painted = 0;
        }
        Log("widgets-cost", counts);
    };
    for (const auto& widget : widgets) widget->painted = 0;
    char line[64];
    snprintf(line, sizeof(line), "all kinds, 30 s: cpu %.3f s", Resting(30000));
    Log("widgets-cost", line);
    drawn("drawn:");
    assumeCovered = true;
    snprintf(line, sizeof(line), "all kinds covered, 30 s: cpu %.3f s", Resting(30000));
    Log("widgets-cost", line);
    drawn("drawn covered:");
    assumeCovered = false;
    for (const auto& kind : widgets::Kinds()) {
        std::wstring target = widgets::DefaultTarget(kind.key);
        Log("widgets-test", Narrow(std::wstring(kind.key) + L" opens " + (target.empty() ? L"(nothing)" : target)));
    }
}

void DesktopWidgets::VerifySelection(auto& step, auto& pictures, auto& again, auto& apart) {
    // A rectangle over the first two selects them and no other.
    if (widgets.size() >= 4) {
        Widget &first = *widgets[1], &second = *widgets[2];
        marqueeStart = POINT{first.px + 4, first.py + 4};
        marqueeMoved = false;
        Marquee(POINT{second.px + second.pw - 4, second.py + second.ph - 4});
        step("rectangle selects", Selection().size() == 2 && first.selected && second.selected);
        pictures(L"selected");
        // Dragged together: both move by the same amount and are saved there.
        float x1 = first.x, y1 = first.y, x2 = second.x, y2 = second.y;
        for (Widget* each : Selection()) each->groupStart = POINT{each->px, each->py};
        POINT corner{first.px - int(480 * screens[0].scale), first.py + int(72 * screens[0].scale)};
        DragGroup(first, corner, corner);
        float dx = first.x - x1, dy = first.y - y1;
        step("group moves together", dx < -200 && std::abs((second.x - x2) - dx) < 1.5f && std::abs((second.y - y2) - dy) < 1.5f);
        DropGroup();
        step("group saved", std::abs(float(Row(first.id)["X"].Number(-1)) - first.x) < .5f && std::abs(float(Row(second.id)["Y"].Number(-1)) - second.y) < .5f);
        step("group apart", apart());
        ClearSelection();
        step("selection cleared", Selection().empty());
        // A colour and a click target of its own are kept over a rebuild.
        std::wstring id = first.id;
        SetRows({id}, "Color", L"orange");
        SetRows({id}, "Open", L"none");
        again();
        bool kept = false;
        for (const auto& widget : widgets)
            if (widget->id == id) kept = widget->color == L"orange" && widget->open == L"none";
        step("colour and target kept", kept);
    }
}

std::string DesktopWidgets::CaptureWidgetPicker(const std::wstring& folder, auto& shootScreen, std::string& report) {
    // A widget's right-click menu, pictured and dismissed.
    if (!widgets.empty()) {
        static std::function<void()> shot;
        shot = [&] {
            shootScreen(folder + L"\\menu.png");
            glass_menu::Cancel();
        };
        SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR id, DWORD) {
            KillTimer(nullptr, id);
            if (shot) shot();
        });
        Menu(*widgets.front());
        shot = nullptr;
    }

    // The gallery and the app list.
    ProbeGallery(true);
    Pump(1200);
    shootScreen(folder + L"\\gallery.png");
    ProbeGallery(false);
    picker = std::make_unique<AppPicker>();
    picker->Open();
    Pump(900);
    shootScreen(folder + L"\\picker.png");
    picker->Hide();
    return report;
}

void DesktopWidgets::CheckWidgetKinds(auto& step, auto& pictures, auto& again) {
    // Every kind in its first size, tidied into columns.
    {
        Json empty = Json::Array();
        data::Save(L"desktop-widgets.json", empty);
        again();
        screens = ReadWidgetScreens();
        for (const auto& kind : widgets::Kinds()) {
            Add(kind.key, kind.spans.front(), 0, 24, 24);
            again();
        }
        step("every kind shown", widgets.size() == widgets::Kinds().size());
        Pump(4000);
        pictures(L"kinds");
        RecordWidgetCost();
    }

    // The arrival motion, caught on the way.
    for (const auto& widget : widgets) {
        widget->appear = 0;
        widget->delay = 0;
        Animate(*widget);
    }
    Pump(170);
    pictures(L"arrival-a");
    Pump(160);
    pictures(L"arrival-b");
    Pump(900);
}

bool DesktopWidgets::VerifyWidgetScreens() {
    for (size_t a = 0; a < widgets.size(); ++a)
        for (size_t b = a + 1; b < widgets.size(); ++b) {
            const Widget &p = *widgets[a], &q = *widgets[b];
            if (p.screen == q.screen && p.x < q.x + q.width && q.x < p.x + p.width && p.y < q.y + q.height && q.y < p.y + p.height) return true;
        }
    return false;
}

void DesktopWidgets::CheckLostTarget(auto& step) {
    auto& sample = *widgets.front();
    sample.target.Reset();
    Paint(sample);
    step("lost target hides the input window", sample.retryDrawing && !IsWindowVisible(sample.window));
    Pump(1350);
    step("retry recreates the layered widget", !sample.retryDrawing && sample.target && IsWindowVisible(sample.window));
}

// False when the widgets went away meanwhile.
bool DesktopWidgets::CheckDesktopChild(auto& step) {
    const auto count = widgets.size();
    const HWND original = widgets.front()->window;
    RefreshDisplays(false);
    step("unchanged work area keeps the existing child", widgets.size() == count && widgets.front()->window == original);
    if (widgets.empty()) return false;
    auto& sample = *widgets.front();
    const auto x = sample.px, y = sample.py;
    SetWindowPos(sample.window, nullptr, 7, 9, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_HIDEWINDOW);
    MaintainHost();
    RECT actual{};
    step("restore hidden and displaced child", IsWindowVisible(sample.window) &&
         GetWindowRect(sample.window, &actual) && actual.left == x && actual.top == y);
    sample.held = sample.dragging = true;
    sample.x += 35;
    SendMessageW(sample.window, WM_CAPTURECHANGED, 0, 0);
    Pump(500);
    RECT cancelled{};
    step("interrupted drag preserves saved position", !widgets.empty() &&
         GetWindowRect(widgets.front()->window, &cancelled) && cancelled.left == x && cancelled.top == y);
    if (!widgets.empty()) DestroyWindow(widgets.front()->window);
    MaintainHost();
    step("replace destroyed desktop child at saved position", widgets.size() == count &&
         IsWindowVisible(widgets.front()->window) && widgets.front()->px == x && widgets.front()->py == y);
    return true;
}

std::string DesktopWidgets::Check(const std::wstring& folder, const std::function<void(const std::wstring&)>& shootScreen) {
    if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) == 0) return "";
    std::string report;
    auto step = [&](const char* name, bool ok) {
        report += ok ? "1" : "0";
        Log("widgets-test", std::string(name) + (ok ? ": ok" : ": FAILED"));
    };
    auto pictures = [&](const wchar_t* name) {
        std::wstring into = folder + L"\\" + name;
        CreateDirectoryW(into.c_str(), nullptr);
        return SavePictures(into);
    };
    auto again = [&] {
        Forget();
        Rebuild();
        Pump(1500);
    };
    auto apart = [&] { return !VerifyWidgetScreens(); };

    // The default arrangement.
    screens = ReadWidgetScreens();
    step("default written", WriteDefault());
    again();
    Pump(2500);  // the load and the network rates need a second reading
    step("default shown apart", widgets.size() >= 6 && apart());
    if (check_part::Rest()) {
        pictures(L"default");
        if (!widgets.empty()) {
            CheckLostTarget(step);
        }

        if (!widgets.empty() && !CheckDesktopChild(step)) return report;
        VerifySelection(step, pictures, again, apart);

        CheckWidgetKinds(step, pictures, again);
        step("arrival settles", std::all_of(widgets.begin(), widgets.end(), [](const auto& widget) { return widget->appear >= 1 && !FrameClock::Instance().Running(widget.get()); }));
    }

    // Its windows come up over everything; the widgets above stay under every other window.
    return check_part::Screen() ? CaptureWidgetPicker(folder, shootScreen, report) : report;
}

}  // namespace otb
