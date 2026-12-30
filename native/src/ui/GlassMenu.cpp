#include "gfx/FrameClock.h"
#include "gfx/Colours.h"
#include "gfx/FramePacer.h"
#include "ui/FluidArrival.h"
#include "ui/GlassMenu.h"
#include "core/RustFeatures.h"

#include <windowsx.h>

#include <algorithm>
#include <memory>

#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Readability.h"
#include "ui/Style.h"

namespace otb {

namespace {

// MenuTheme: padding 6, rows MinHeight 40 with a margin of 1 and padding 11,8,14,8, the icon column 28, separators 1
// high with 6 above and below, radius 24 (Glass95), the width 214..400 less the template's 10 margins.
constexpr float kPadding = 6, kRow = 40, kRowMargin = 1, kIconColumn = 28, kLeft = 11, kRight = 14, kSeparator = 13, kRadius = 24;
constexpr float kMinWidth = 200, kMaxWidth = 380, kChevron = 18;
constexpr UINT_PTR kSubmenuTimer = 1;

// One menu window: the main menu (0) or an open submenu (1).
struct Level {
    std::unique_ptr<Surface> surface;
    std::vector<GlassMenuItem> items;
    std::vector<D2D1_RECT_F> rows;
    float width = 0, height = 0;
    int hover = -1;
    bool tracking = false;
};

struct State {
    Level levels[2];
    int openParent = -1;   // the main row whose submenu shows
    int pendingParent = -1;  // the main row whose submenu waits for the hover delay
    int chosen = 0;
    FluidArrival arrivals[2];
    bool done = false, swallowUp = false;
    HHOOK mouse = nullptr, keys = nullptr;
    POINT keyedAt{LONG_MIN, LONG_MIN};  // where the pointer rested at the last key: only a real move takes the choice back
};
State* active = nullptr;
std::unique_ptr<Surface> spare[2];

bool Separator(const GlassMenuItem& item) { return item.text.empty(); }

void Render(int index) {
    Level& level = active->levels[index];
    level.surface->Draw([&](ID2D1DeviceContext* context) {
        active->arrivals[index].Content(context, D2D1::RectF(0, 0, level.width, level.height), style::Glass95() ? kRadius : 18, [&] {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, 0x22 / 255.f), brush.Put());
        if (!brush) return;
        for (size_t i = 0; i < level.items.size(); ++i) {
            const auto& item = level.items[i];
            const D2D1_RECT_F& row = level.rows[i];
            if (Separator(item)) {
                brush->SetColor(D2D1::ColorF(colour::kBlack, 0x27 / 255.f));
                context->FillRectangle(D2D1::RectF(row.left + 13, row.top + 6, row.right - 13, row.top + 7), brush.Get());
                continue;
            }
            bool open = index == 0 && int(i) == active->openParent;
            if ((int(i) == level.hover || open) && item.enabled) {
                brush->SetColor(D2D1::ColorF(colour::kBlack, 0x22 / 255.f));
                context->FillRoundedRectangle(D2D1::RoundedRect(row, 12, 12), brush.Get());
            }
            D2D1_COLOR_F ink = material::Text(item.enabled ? 1.f : .4f);
            float middle = (row.top + row.bottom) / 2, right = row.right - kRight;
            if (item.glyph) glyphs::Draw(context, item.glyph, ink, D2D1::Point2F(row.left + kLeft + 9, middle), 18);
            if (!item.children.empty()) {
                // The WPF submenu arrow at the row's end.
                draw::Label(context, L"›", 15, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(right - kChevron, row.top, right, row.bottom), ink, false);
                right -= kChevron;
            }
            draw::Label(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(row.left + kLeft + kIconColumn, row.top, right, row.bottom), ink, false);
        }
        });
    });
}

int RowAt(const Level& level, float x, float y) {
    for (size_t i = 0; i < level.rows.size(); ++i) {
        const D2D1_RECT_F& row = level.rows[i];
        if (x >= row.left && x < row.right && y >= row.top && y < row.bottom && !Separator(level.items[i])) return int(i);
    }
    return -1;
}

float ScaleAt(POINT at) {
    HMONITOR monitor = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    HMODULE shcore = GetModuleHandleW(L"shcore.dll");
    using DpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    auto dpiFor = shcore ? reinterpret_cast<DpiFn>(GetProcAddress(shcore, "GetDpiForMonitor")) : nullptr;
    if (dpiFor) dpiFor(monitor, 0, &dpiX, &dpiY);
    return dpiX / 96.f;
}

// Sizes a level to its words and lays out its rows.
void Measure(Level& level) {
    float words = 0;
    bool arrows = false;
    for (const auto& item : level.items) {
        if (Separator(item)) continue;
        words = std::max(words, draw::TextWidth(item.text, 13, DWRITE_FONT_WEIGHT_NORMAL));
        arrows = arrows || !item.children.empty();
    }
    level.width = std::clamp(words + kLeft + kIconColumn + kRight + (arrows ? kChevron : 0) + kRowMargin * 2 + kPadding * 2 + 2, kMinWidth, kMaxWidth);
    level.rows.clear();
    float y = kPadding;
    for (const auto& item : level.items) {
        bool line = Separator(item);
        float tall = line ? kSeparator : kRow + kRowMargin * 2;
        level.rows.push_back(D2D1::RectF(kPadding + kRowMargin, y + (line ? 0 : kRowMargin), level.width - kPadding - kRowMargin, y + tall - (line ? 0 : kRowMargin)));
        y += tall;
    }
    level.height = y + kPadding;
}

// Shows a level with its top-left (pixels) at `x, top`, kept on the monitor of `anchor`.
void Show(int index, int x, int top, POINT anchor, bool flipLeftFrom, int leftEdge) {
    Level& level = active->levels[index];
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &info);
    float scale = ScaleAt(anchor);
    int pw = int(level.width * scale + .5f), ph = int(level.height * scale + .5f);
    if (x + pw > info.rcMonitor.right) x = flipLeftFrom ? leftEdge - pw : info.rcMonitor.right - pw;
    if (top + ph > info.rcMonitor.bottom) top = info.rcMonitor.bottom - ph;
    x = std::clamp<int>(x, info.rcMonitor.left, std::max<int>(info.rcMonitor.left, info.rcMonitor.right - pw));
    top = std::clamp<int>(top, info.rcMonitor.top, std::max<int>(info.rcMonitor.top, info.rcMonitor.bottom - ph));
    level.surface->Place(x, top, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, level.width, level.height);
    float radius = style::Glass95() ? kRadius : 18;  // MenuTheme
    int legibility = readability::At(level.surface->Handle(), scale);
    FluidArrival& arrival = active->arrivals[index];
    arrival.Begin([index, shape, radius, legibility] {
        active->arrivals[index].Glass(*active->levels[index].surface, shape, radius, legibility);
        Render(index);
    });
    arrival.Glass(*level.surface, shape, radius, legibility);
    level.surface->SetPlateOpacity(1);
    level.surface->SetBackdropOpacity(1);
    level.surface->SetContentMotion(1, 1, .5f, 0, 0);
    Render(index);
    level.surface->Show();
}

void CloseSubmenu() {
    if (active->openParent < 0) return;
    active->openParent = -1;
    active->levels[1].hover = -1;
    active->levels[1].surface->Hide();
    Render(0);
}

void OpenSubmenu(int parent) {
    Level& main = active->levels[0];
    if (parent < 0 || main.items[parent].children.empty() || !main.items[parent].enabled) return;
    if (active->openParent == parent) return;
    CloseSubmenu();
    Level& sub = active->levels[1];
    sub.items = main.items[parent].children;
    sub.hover = -1;
    Measure(sub);
    active->openParent = parent;
    // Beside the row (overlapping the menu's padding), its first row level with the parent; left when no room.
    RECT window;
    GetWindowRect(main.surface->Handle(), &window);
    float scale = main.surface->Scale();
    const D2D1_RECT_F& row = main.rows[parent];
    int x = window.left + int((main.width - 2) * scale), top = window.top + int((row.top - kPadding - kRowMargin) * scale);
    Show(1, x, top, POINT{window.right, window.top}, true, window.left + int(2 * scale));
    Render(0);
}

bool Inside(int index, POINT point) {
    const Level& level = active->levels[index];
    if (!level.surface || !level.surface->Visible()) return false;
    RECT window;
    GetWindowRect(level.surface->Handle(), &window);
    return PtInRect(&window, point) != FALSE;
}

LRESULT CALLBACK MouseHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && active) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        bool press = w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN;
        bool release = w == WM_LBUTTONUP || w == WM_RBUTTONUP || w == WM_MBUTTONUP;
        if (press && !glass_menu::Contains(data->pt)) {
            // A press elsewhere dismisses the menu and is taken, as with Windows menus, with its release.
            active->done = true;
            active->swallowUp = true;
            PostMessageW(active->levels[0].surface->Handle(), WM_NULL, 0, 0);
            return 1;
        }
        if (release && active->swallowUp) {
            active->swallowUp = false;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static void TrackMenuLevel(auto& level, int& row);

// Arrows, Home, End and Enter, as in a Windows menu (native/rust/otb_core/src/menu.rs). False for a key it does not take.
static bool MenuKey(DWORD key) {
    if (key != VK_RETURN && (key < VK_END || key > VK_DOWN)) return false;
    const int index = active->openParent >= 0 ? 1 : 0;
    Level& level = active->levels[index];
    GetCursorPos(&active->keyedAt);
    KillTimer(active->levels[0].surface->Handle(), kSubmenuTimer);
    active->pendingParent = -1;
    std::vector<uint8_t> usable;
    for (const auto& item : level.items) usable.push_back(!Separator(item) && item.enabled);
    int row = level.hover;
    const bool chosen = row >= 0 && row < int(usable.size()) && usable[size_t(row)];
    if (key == VK_LEFT) {
        if (index) CloseSubmenu();
    } else if (key == VK_RETURN || key == VK_RIGHT) {
        if (!chosen || (key == VK_RIGHT && level.items[size_t(row)].children.empty())) return true;
        TrackMenuLevel(level, row);
        if (active->done) PostMessageW(active->levels[0].surface->Handle(), WM_NULL, 0, 0);
        else if (!index) MenuKey(VK_HOME);
    } else if (const int next = otb_menu_key(usable.data(), usable.size(), row, key, false); next >= 0) {
        level.hover = next;
        Render(index);
    }
    return true;
}

LRESULT CALLBACK KeyHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && active && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
        if (data->vkCode == VK_ESCAPE && active->openParent >= 0) {
            // Escape closes the submenu first, as in WPF.
            CloseSubmenu();
            return 1;
        }
        if (data->vkCode == VK_ESCAPE || data->vkCode == VK_MENU || data->vkCode == VK_LWIN || data->vkCode == VK_RWIN) {
            active->done = true;
            PostMessageW(active->levels[0].surface->Handle(), WM_NULL, 0, 0);
            if (data->vkCode == VK_ESCAPE) return 1;
        }
        if (!active->done && MenuKey(data->vkCode)) return 1;
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static bool PressMenuRow(int& index, auto& level, float& x, float& y) {
    if (!level.tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, level.surface->Handle(), 0};
        TrackMouseEvent(&track);
        level.tracking = true;
    }
    POINT now;
    if (GetCursorPos(&now) && now.x == active->keyedAt.x && now.y == active->keyedAt.y) return false;
    int row = RowAt(level, x, y);
    if (row != level.hover) {
        level.hover = row;
        if (index == 0) {
            // Another row of the main menu: its submenu (if any) after the menu delay; the open one closes then.
            KillTimer(level.surface->Handle(), kSubmenuTimer);
            active->pendingParent = -1;
            if (row >= 0 && row != active->openParent) {
                UINT delay = 400;
                SystemParametersInfoW(SPI_GETMENUSHOWDELAY, 0, &delay, 0);
                active->pendingParent = row;
                if (level.items[row].children.empty()) {
                    if (active->openParent >= 0) SetTimer(level.surface->Handle(), kSubmenuTimer, delay, nullptr);
                } else {
                    SetTimer(level.surface->Handle(), kSubmenuTimer, delay, nullptr);
                }
            }
        }
        Render(index);
    }
    return false;
}

static void TrackMenuLevel(auto& level, int& row) {
    if (!level.items[row].children.empty()) {
        OpenSubmenu(row);
    } else {
        active->chosen = level.items[row].id;
        active->done = true;
    }
}

static bool OpenPendingSubmenu(auto& level) {
    KillTimer(level.surface->Handle(), kSubmenuTimer);
    if (active->pendingParent >= 0 && active->pendingParent == level.hover) {
        if (level.items[active->pendingParent].children.empty()) CloseSubmenu();
        else OpenSubmenu(active->pendingParent);
    }
    active->pendingParent = -1;
    return true;
}

bool Message(int index, UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!active) return false;
    Level& level = active->levels[index];
    float scale = level.surface->Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case WM_TIMER:
        if (w == kSubmenuTimer && index == 0) {
            return OpenPendingSubmenu(level);
        }
        return false;
    case WM_MOUSEMOVE: {
        return PressMenuRow(index, level, x, y);
    }
    case WM_MOUSELEAVE:
        level.tracking = false;
        if (level.hover != -1) {
            level.hover = -1;
            Render(index);
        }
        return false;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        int row = RowAt(level, x, y);
        if (row >= 0 && level.items[row].enabled) {
            TrackMenuLevel(level, row);
        }
        result = 0;
        return true;
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

}  // namespace

bool glass_menu::Contains(POINT point) { return active && (Inside(0, point) || Inside(1, point)); }

void glass_menu::Cancel() {
    if (!active) return;
    active->done = true;
    PostMessageW(active->levels[0].surface->Handle(), WM_NULL, 0, 0);
}

namespace glass_menu {
static void PumpMenuEvents(auto& state, auto& message, bool& quit, int& code, auto& clock) {
    while (!state.done && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            quit = true;
            code = int(message.wParam);
            state.done = true;
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    clock.Tick();
    FramePacer::Instance().Wait();
    return;
}

static int CreateMenuSurface(auto& state, POINT& cursor) {
    Level& main = state.levels[0];
    ScreenToClient(main.surface->Handle(), &cursor);
    main.hover = RowAt(main, cursor.x / main.surface->Scale(), cursor.y / main.surface->Scale());
    Render(0);
    state.mouse = SetWindowsHookExW(WH_MOUSE_LL, &MouseHook, GetModuleHandleW(nullptr), 0);
    state.keys = SetWindowsHookExW(WH_KEYBOARD_LL, &KeyHook, GetModuleHandleW(nullptr), 0);
    MSG message;
    bool quit = false;
    int code = 0;
    while (!state.done) {
        auto& clock = FrameClock::Instance();
        if (clock.Active()) {
            PumpMenuEvents(state, message, quit, code, clock);
            continue;
        }
        BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            quit = got == 0;
            code = int(message.wParam);
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    for (auto& arrival : state.arrivals) arrival.Stop();
    if (state.mouse) UnhookWindowsHookEx(state.mouse);
    if (state.keys) UnhookWindowsHookEx(state.keys);
    KillTimer(main.surface->Handle(), kSubmenuTimer);
    for (int i = 0; i < 2; ++i) {
        if (state.levels[i].surface->Visible()) state.levels[i].surface->Hide();
        state.levels[i].surface->OnMessage(nullptr);
        spare[i] = std::move(state.levels[i].surface);
    }
    active = nullptr;
    if (quit) PostQuitMessage(code);
    return state.chosen;
}
}  // namespace glass_menu

int glass_menu::Run(const std::vector<GlassMenuItem>& items, POINT at) {
    if (active || items.empty()) return 0;
    State state;
    for (int i = 0; i < 2; ++i) {
        if (!spare[i]) spare[i].reset(new Surface(L"One TaskBar · 메뉴", false, true));
        state.levels[i].surface = std::move(spare[i]);
        state.levels[i].surface->OnMessage([i](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(i, message, w, l, result); });
    }
    state.levels[0].items = items;
    active = &state;
    ++modalLoops;
    Measure(state.levels[0]);
    // Below and right of the point (the C# template's 10 margin), above or left of it when there is no room.
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &info);
    float scale = ScaleAt(at);
    int pw = int(state.levels[0].width * scale + .5f), ph = int(state.levels[0].height * scale + .5f), gap = int(10 * scale + .5f);
    int x = at.x + gap, top = at.y + gap;
    if (x + pw > info.rcMonitor.right) x = at.x - gap - pw;
    if (top + ph > info.rcMonitor.bottom) top = at.y - gap - ph;
    POINT cursor = at;
    Show(0, x, top, at, false, 0);
    return CreateMenuSurface(state, cursor);
}

bool glass_menu::CheckKeys(const std::function<void(HWND)>& shown) {
    if (active) return false;
    State state;
    for (int i = 0; i < 2; ++i) state.levels[i].surface = std::make_unique<Surface>(L"One TaskBar · 메뉴 점검", false, true);
    Level &menu = state.levels[0], &sub = state.levels[1];
    menu.items = {{1, L"새로 열기", "window"}, {}, {2, L"독에 고정", "pin", false}, {3, L"창 관리", "window"}, {4, L"창 닫기", "close"}};
    menu.items[3].children = {{5, L"항상 위에 표시", "pin"}, {6, L"모두 최소화", "show-desktop"}};
    active = &state;
    Measure(menu);
    Show(0, 200, 200, POINT{200, 200}, false, 0);
    bool ok = MenuKey(VK_DOWN) && menu.hover == 0;
    ok = MenuKey(VK_DOWN) && menu.hover == 3 && ok;
    ok = MenuKey(VK_RIGHT) && state.openParent == 3 && sub.hover == 0 && ok;
    ok = MenuKey(VK_UP) && sub.hover == 1 && ok;
    if (shown) shown(sub.surface->Handle());
    ok = MenuKey(VK_LEFT) && state.openParent == -1 && !state.done && ok;
    ok = MenuKey(VK_END) && menu.hover == 4 && MenuKey(VK_DOWN) && menu.hover == 0 && !MenuKey('A') && ok;
    ok = MenuKey(VK_RETURN) && state.done && state.chosen == 1 && ok;
    for (auto& arrival : state.arrivals) arrival.Stop();
    for (auto& level : state.levels) level.surface->Hide();
    active = nullptr;
    return ok;
}

}  // namespace otb
