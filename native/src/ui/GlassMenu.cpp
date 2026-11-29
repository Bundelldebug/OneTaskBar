#include "ui/GlassMenu.h"

#include <windowsx.h>

#include <algorithm>
#include <memory>

#include "gfx/Surface.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

namespace {

// MenuTheme: padding 6, rows MinHeight 40 with a margin of 1 and padding 11,8,14,8, the icon column 28, separators 1
// high with 6 above and below, radius 24 (Glass95), the width 214..400 less the template's 10 margins.
constexpr float kPadding = 6, kRow = 40, kRowMargin = 1, kIconColumn = 28, kLeft = 11, kRight = 14, kSeparator = 13, kRadius = 24;
constexpr float kMinWidth = 200, kMaxWidth = 380;

struct State {
    std::unique_ptr<Surface> surface;
    std::vector<GlassMenuItem> items;
    std::vector<D2D1_RECT_F> rows;
    float width = 0, height = 0;
    int hover = -1, chosen = 0;
    bool done = false, tracking = false, swallowUp = false;
    HHOOK mouse = nullptr, keys = nullptr;
};
State* active = nullptr;

void Render() {
    State& state = *active;
    state.surface->Draw([&](ID2D1DeviceContext* context) {
        context->Clear(D2D1::ColorF(0, 0, 0, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0x22 / 255.f), brush.Put());
        if (!brush) return;
        for (size_t i = 0; i < state.items.size(); ++i) {
            const auto& item = state.items[i];
            const D2D1_RECT_F& row = state.rows[i];
            if (item.text.empty()) {
                brush->SetColor(D2D1::ColorF(0, 0, 0, 0x27 / 255.f));
                context->FillRectangle(D2D1::RectF(row.left + 13, row.top + 6, row.right - 13, row.top + 7), brush.Get());
                continue;
            }
            if (int(i) == state.hover && item.enabled) {
                brush->SetColor(D2D1::ColorF(0, 0, 0, 0x22 / 255.f));
                context->FillRoundedRectangle(D2D1::RoundedRect(row, 12, 12), brush.Get());
            }
            D2D1_COLOR_F ink = material::Text(item.enabled ? 1.f : .4f);
            float middle = (row.top + row.bottom) / 2;
            if (item.glyph) glyphs::Draw(context, item.glyph, ink, D2D1::Point2F(row.left + kLeft + 9, middle), 18);
            draw::Label(context, item.text, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(row.left + kLeft + kIconColumn, row.top, row.right - kRight, row.bottom), ink,
                        false);
        }
    });
}

int RowAt(float x, float y) {
    for (size_t i = 0; i < active->rows.size(); ++i) {
        const D2D1_RECT_F& row = active->rows[i];
        if (x >= row.left && x < row.right && y >= row.top && y < row.bottom && !active->items[i].text.empty()) return int(i);
    }
    return -1;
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
            PostMessageW(active->surface->Handle(), WM_NULL, 0, 0);
            return 1;
        }
        if (release && active->swallowUp) {
            active->swallowUp = false;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

LRESULT CALLBACK KeyHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && active && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        auto* data = reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
        if (data->vkCode == VK_ESCAPE || data->vkCode == VK_MENU || data->vkCode == VK_LWIN || data->vkCode == VK_RWIN) {
            active->done = true;
            PostMessageW(active->surface->Handle(), WM_NULL, 0, 0);
            if (data->vkCode == VK_ESCAPE) return 1;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

bool Message(UINT message, WPARAM, LPARAM l, LRESULT& result) {
    if (!active) return false;
    float scale = active->surface->Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case WM_MOUSEMOVE: {
        if (!active->tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, active->surface->Handle(), 0};
            TrackMouseEvent(&track);
            active->tracking = true;
        }
        int row = RowAt(x, y);
        if (row != active->hover) {
            active->hover = row;
            Render();
        }
        return false;
    }
    case WM_MOUSELEAVE:
        active->tracking = false;
        if (active->hover != -1) {
            active->hover = -1;
            Render();
        }
        return false;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        int row = RowAt(x, y);
        if (row >= 0 && active->items[row].enabled) {
            active->chosen = active->items[row].id;
            active->done = true;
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

bool glass_menu::Contains(POINT point) {
    if (!active || !active->surface->Visible()) return false;
    RECT window;
    GetWindowRect(active->surface->Handle(), &window);
    return PtInRect(&window, point) != FALSE;
}

void glass_menu::Cancel() {
    if (!active) return;
    active->done = true;
    PostMessageW(active->surface->Handle(), WM_NULL, 0, 0);
}

int glass_menu::Run(const std::vector<GlassMenuItem>& items, POINT at) {
    if (active || items.empty()) return 0;
    static std::unique_ptr<Surface> shared;
    if (!shared) shared.reset(new Surface(L"One TaskBar · 메뉴", false, true));
    State state;
    state.surface = std::move(shared);
    state.items = items;
    active = &state;
    state.surface->OnMessage(&Message);
    // Size to the words.
    float words = 0;
    for (const auto& item : items)
        if (!item.text.empty()) words = std::max(words, draw::TextWidth(item.text, 13, DWRITE_FONT_WEIGHT_NORMAL));
    state.width = std::clamp(words + kLeft + kIconColumn + kRight + kRowMargin * 2 + kPadding * 2 + 2, kMinWidth, kMaxWidth);
    float y = kPadding;
    for (const auto& item : items) {
        float tall = item.text.empty() ? kSeparator : kRow + kRowMargin * 2;
        state.rows.push_back(D2D1::RectF(kPadding + kRowMargin, y + (item.text.empty() ? 0 : kRowMargin), state.width - kPadding - kRowMargin,
                                         y + tall - (item.text.empty() ? 0 : kRowMargin)));
        y += tall;
    }
    state.height = y + kPadding;
    // Below and right of the point (the C# template's 10 margin), above or left of it when there is no room.
    HMONITOR monitor = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    UINT dpiX = 96, dpiY = 96;
    HMODULE shcore = GetModuleHandleW(L"shcore.dll");
    using DpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    auto dpiFor = shcore ? reinterpret_cast<DpiFn>(GetProcAddress(shcore, "GetDpiForMonitor")) : nullptr;
    if (dpiFor) dpiFor(monitor, 0, &dpiX, &dpiY);
    float scale = dpiX / 96.f;
    int pw = int(state.width * scale + .5f), ph = int(state.height * scale + .5f), gap = int(10 * scale + .5f);
    int x = at.x + gap, top = at.y + gap;
    if (x + pw > info.rcMonitor.right) x = at.x - gap - pw;
    if (top + ph > info.rcMonitor.bottom) top = at.y - gap - ph;
    x = std::clamp<int>(x, info.rcMonitor.left, std::max<int>(info.rcMonitor.left, info.rcMonitor.right - pw));
    top = std::clamp<int>(top, info.rcMonitor.top, std::max<int>(info.rcMonitor.top, info.rcMonitor.bottom - ph));
    state.surface->Place(x, top, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, state.width, state.height);
    state.surface->SetGlassShape(shape, kRadius);
    state.surface->DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, shape, kRadius); });
    state.surface->SetPlateOpacity(1);
    state.surface->SetBackdropOpacity(1);
    state.surface->SetContentMotion(1, 1, .5f, 0, 0);
    POINT cursor;
    GetCursorPos(&cursor);
    ScreenToClient(state.surface->Handle(), &cursor);
    state.hover = RowAt(cursor.x / state.surface->Scale(), cursor.y / state.surface->Scale());
    Render();
    state.surface->Show();
    state.mouse = SetWindowsHookExW(WH_MOUSE_LL, &MouseHook, GetModuleHandleW(nullptr), 0);
    state.keys = SetWindowsHookExW(WH_KEYBOARD_LL, &KeyHook, GetModuleHandleW(nullptr), 0);
    MSG message;
    bool quit = false;
    int code = 0;
    while (!state.done) {
        BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            quit = got == 0;
            code = int(message.wParam);
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (state.mouse) UnhookWindowsHookEx(state.mouse);
    if (state.keys) UnhookWindowsHookEx(state.keys);
    state.surface->Hide();
    state.surface->OnMessage(nullptr);
    active = nullptr;
    shared = std::move(state.surface);
    if (quit) PostQuitMessage(code);
    return state.chosen;
}

}  // namespace otb
