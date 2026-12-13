// Picking several widgets and moving them together. A drag across the empty desktop selects the widgets its rectangle
// crosses, as it does the desktop's icons (Explorer draws the rectangle); Ctrl+click adds or removes one. The drag is
// followed through raw mouse input, which observes without holding up the system's pointer; only button changes are
// looked at, and a short timer follows the pointer while the button is down on the desktop.
#include <windows.h>
#include <oleacc.h>

#include <algorithm>
#include <cmath>

#include "core/Com.h"
#include "core/Log.h"
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetHost.h"

namespace otb {

namespace {

const wchar_t* kWatcherClass = L"OneTaskBar.Native.WidgetSelection";
constexpr UINT_PTR kFollow = 7;
constexpr float kStep = 24;

std::wstring ClassOf(HWND window) {
    wchar_t name[80] = L"";
    GetClassNameW(window, name, 80);
    return name;
}

// The desktop's icon view (the list inside SHELLDLL_DefView).
bool IsDesktopList(HWND window) {
    return window && ClassOf(window) == L"SysListView32" && ClassOf(GetParent(window)) == L"SHELLDLL_DefView";
}

// A press on an icon starts an icon drag, not a selection.
bool OnIcon(POINT at) {
    Com<IAccessible> accessible;
    VARIANT child{};
    if (FAILED(AccessibleObjectFromPoint(at, accessible.Put(), &child)) || !accessible) return false;
    VARIANT role{};
    bool icon = SUCCEEDED(accessible->get_accRole(child, &role)) && role.vt == VT_I4 && role.lVal == ROLE_SYSTEM_LISTITEM;
    VariantClear(&role);
    VariantClear(&child);
    return icon;
}

bool LeftDown() { return GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0; }

}  // namespace

std::vector<DesktopWidgets::Widget*> DesktopWidgets::Selection() const {
    std::vector<Widget*> result;
    for (const auto& widget : widgets)
        if (widget->selected) result.push_back(widget.get());
    return result;
}

void DesktopWidgets::Select(Widget& widget, bool selected) {
    if (selected) chosen.insert(widget.id);
    else chosen.erase(widget.id);
    if (widget.selected == selected) return;
    widget.selected = selected;
    Present(widget);
}

void DesktopWidgets::ClearSelection() {
    chosen.clear();
    for (const auto& widget : widgets)
        if (widget->selected) {
            widget->selected = false;
            Present(*widget);
        }
}

void DesktopWidgets::WatchDesktop() {
    if (watcher) return;
    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = &DesktopWidgets::Watcher;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = kWatcherClass;
    RegisterClassExW(&type);
    watcher = CreateWindowExW(0, kWatcherClass, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!watcher) return;
    SetWindowLongPtrW(watcher, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    RAWINPUTDEVICE mouse{1, 2, RIDEV_INPUTSINK, watcher};
    if (!RegisterRawInputDevices(&mouse, 1, sizeof(mouse))) Log("widgets", "desktop selection unavailable");
}

void DesktopWidgets::StopWatching() {
    if (!watcher) return;
    RAWINPUTDEVICE mouse{1, 2, RIDEV_REMOVE, nullptr};
    RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
    DestroyWindow(watcher);
    watcher = nullptr;
    marquee = false;
}

// The rectangle from where the button went down to the pointer.
void DesktopWidgets::Marquee(POINT now) {
    if (!marqueeMoved && std::abs(now.x - marqueeStart.x) <= 6 && std::abs(now.y - marqueeStart.y) <= 6) return;
    marqueeMoved = true;
    RECT area{std::min(now.x, marqueeStart.x), std::min(now.y, marqueeStart.y), std::max(now.x, marqueeStart.x) + 1, std::max(now.y, marqueeStart.y) + 1};
    for (const auto& widget : widgets) {
        RECT own{widget->px, widget->py, widget->px + widget->pw, widget->py + widget->ph}, common;
        Select(*widget, IntersectRect(&common, &own, &area) != 0);
    }
}

void DesktopWidgets::EndMarquee() {
    if (!marquee) return;
    POINT now;
    GetCursorPos(&now);
    Marquee(now);
    marquee = false;
    KillTimer(watcher, kFollow);
}

LRESULT CALLBACK DesktopWidgets::Watcher(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<DesktopWidgets*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == WM_TIMER && w == kFollow) {
        POINT now;
        GetCursorPos(&now);
        if (LeftDown()) self->Marquee(now);
        else self->EndMarquee();
        return 0;
    }
    if (self && message == WM_INPUT) {
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) && input.header.dwType == RIM_TYPEMOUSE) {
            USHORT flags = input.data.mouse.usButtonFlags;
            if (!flags) return DefWindowProcW(window, message, w, l);  // movement only
            bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
            if (flags & (swapped ? RI_MOUSE_RIGHT_BUTTON_UP : RI_MOUSE_LEFT_BUTTON_UP)) self->EndMarquee();
            else if (flags & (swapped ? RI_MOUSE_RIGHT_BUTTON_DOWN : RI_MOUSE_LEFT_BUTTON_DOWN)) {
                POINT at;
                GetCursorPos(&at);
                HWND hit = WindowFromPoint(at);
                DWORD process = 0;
                GetWindowThreadProcessId(hit, &process);
                // Presses on the widgets, the menus and the rest of the app are theirs.
                if (process != GetCurrentProcessId()) {
                    // Ctrl keeps what is already chosen (a click elsewhere on the desktop lets it go).
                    if (GetAsyncKeyState(VK_CONTROL) >= 0) self->ClearSelection();
                    if (IsDesktopList(hit) && !OnIcon(at)) {
                        self->marquee = true;
                        self->marqueeMoved = false;
                        self->marqueeStart = at;
                        SetTimer(window, kFollow, 33, nullptr);
                    }
                }
            }
        }
    }
    return DefWindowProcW(window, message, w, l);
}

void DesktopWidgets::MoveSelectedWidgets(auto& grabbed, int& target, auto& screen, auto& group, float& x, float& y) {
    // Where the others stand relative to the grabbed one.
    float lowX = 0, lowY = 0, highX = grabbed.width, highY = grabbed.height;
    for (Widget* each : group) {
        float dx = (each->groupStart.x - grabbed.groupStart.x) / screen.scale, dy = (each->groupStart.y - grabbed.groupStart.y) / screen.scale;
        lowX = std::min(lowX, dx);
        lowY = std::min(lowY, dy);
        highX = std::max(highX, dx + each->width);
        highY = std::max(highY, dy + each->height);
    }
    // The whole group snaps by the grabbed widget to the grid and to widgets outside the group.
    std::vector<float> xs{kStep - lowX, screen.width - kStep - highX}, ys{kStep - lowY, screen.height - kStep - highY};
    for (const auto& other : widgets) {
        if (other->selected || other->screen != target) continue;
        float left = other->x, top = other->y, right = left + other->width, bottom = top + other->height;
        for (float edge : {left, right - grabbed.width, right + WidgetTile::kGap, left - WidgetTile::kGap - grabbed.width}) xs.push_back(edge);
        for (float edge : {top, bottom - grabbed.height, bottom + WidgetTile::kGap, top - WidgetTile::kGap - grabbed.height}) ys.push_back(edge);
    }
    auto closest = [](float value, const std::vector<float>& edges) {
        float best = std::round(value / kStep) * kStep, distance = 14;
        for (float edge : edges)
            if (std::abs(edge - value) < distance) {
                distance = std::abs(edge - value);
                best = edge;
            }
        return best;
    };
    x = closest(x, xs);
    y = closest(y, ys);
    // The group stays whole on the screen.
    x = std::clamp(x, -lowX, std::max(-lowX, screen.width - highX));
    y = std::clamp(y, -lowY, std::max(-lowY, screen.height - highY));
}

// Every selected widget moves by what the grabbed one moves: it snaps against the others, the rest follow, all on the
// monitor under the pointer.
void DesktopWidgets::DragGroup(Widget& grabbed, POINT corner, POINT pointer) {
    int target = WidgetScreenAt(screens, pointer);
    const WidgetScreen& screen = screens[size_t(target)];
    std::vector<Widget*> group = Selection();
    float x = (corner.x - screen.work.left) / screen.scale, y = (corner.y - screen.work.top) / screen.scale;
    MoveSelectedWidgets(grabbed, target, screen, group, x, y);
    for (Widget* each : group) {
        float dx = (each->groupStart.x - grabbed.groupStart.x) / screen.scale, dy = (each->groupStart.y - grabbed.groupStart.y) / screen.scale;
        bool changed = each->screen != target;
        if (changed) {
            each->screen = target;
            each->ReleaseDrawing();
        }
        each->borrowed = false;
        if (changed || each->x != x + dx || each->y != y + dy) Move(*each, x + dx, y + dy);
    }
}

}  // namespace otb
