#include "dock/DockOverflow.h"
#include "gfx/Colours.h"
#include "dock/PopupPlacement.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "gfx/FrameClock.h"
#include "shell/Icons.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr UINT kOutsideMessage = WM_APP + 73;
constexpr UINT_PTR kCloseTimer = 1, kHideTimer = 2;
constexpr float kRadius = 24, kCellWidth = 50, kCellHeight = 52, kMargin = 12;
DockOverflowPanel* hooked = nullptr;
HWND hookedWindow = nullptr;

D2D1_COLOR_F Ink(float alpha) {
    return (style::Fluid() ? !style::Day() : style::DockDark()) ? D2D1::ColorF(colour::kWhite, alpha) : D2D1::ColorF(colour::kDarkInk, alpha);
}

}  // namespace

DockOverflowPanel::DockOverflowPanel() : surface(L"One TaskBar · 숨겨진 앱", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

DockOverflowPanel::~DockOverflowPanel() {
    End();
}

void DockOverflowPanel::Open(const std::vector<Entry>& list, const RECT& key) {
    if (list.empty()) return;
    End();
    entries = list;
    anchor = key;
    scroll = 0;
    hover = down = -1;
    presses.clear();
    Place();
    shown = Tween{};
    shown.value = shown.from = shown.to = 0;
    Render();
    Animate(1, false);
    surface.Show();
    hooked = this;
    hookedWindow = surface.Handle();
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, OutsideHook, GetModuleHandleW(nullptr), 0);
}

// DockOverflow.Fill and DockGeometry.Beside: as wide as its columns, above the key with 12 between.
void DockOverflowPanel::Place() {
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / scale, screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    int count = int(entries.size());
    columns = std::clamp(std::min(8, count), 1, std::max(1, int((screenWidth - 48) / kCellWidth)));
    float rows = std::ceil(count / float(columns));
    float content = rows * kCellHeight + kMargin * 2;
    width = columns * kCellWidth + kMargin * 2;
    height = std::min(std::min(276.f, std::max(60.f, screenHeight - 110)), content);
    scrollMost = std::max(0.f, content - height);
    scroll = std::min(scroll, scrollMost);
    int pw = int(std::lround(width * scale)), ph = int(std::lround(height * scale)), gap = int(std::lround(12 * scale));
    RECT placed = DockBeside(anchor, pw, ph, info.rcMonitor, style::dockEdge, gap);
    surface.Place(placed.left, placed.top, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    surface.SetGlassShape(shape, kRadius);
    surface.DrawPlate([&](ID2D1DeviceContext* context) { material::DockPlate(context, shape, kRadius); });
}

void DockOverflowPanel::Update(const std::vector<Entry>& list) {
    if (!surface.Visible() || leaving) return;
    if (list.empty()) {
        Close();
        return;
    }
    bool resize = list.size() != entries.size();
    entries = list;
    if (resize) Place();
    Render();
}

void DockOverflowPanel::Animate(float to, bool out) {
    leaving = out;
    shown.Start(to, out ? .145 : .34, 1);
    auto apply = [this] {
        float t = std::clamp(shown.value, 0.f, 1.f);
        surface.SetContentMotion(t, .965f + .035f * t, .5f, 1.f, 12 * (1 - t));
        surface.SetPlateOpacity(t);
        surface.SetBackdropOpacity(t);
    };
    apply();
    FrameClock::Instance().Run(this, [this, apply](double seconds) {
        shown.Step(seconds);
        apply();
        // The window goes once the clock is done with it.
        if (!shown.Moving() && leaving) SetTimer(surface.Handle(), kHideTimer, 1, nullptr);
        return shown.Moving();
    });
    if (out && !shown.Moving()) SetTimer(surface.Handle(), kHideTimer, 1, nullptr);
}

void DockOverflowPanel::Close() {
    if (!surface.Visible() || leaving) return;
    KillTimer(surface.Handle(), kCloseTimer);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate(0, true);
}

void DockOverflowPanel::End() {
    leaving = false;
    KillTimer(surface.Handle(), kCloseTimer);
    KillTimer(surface.Handle(), kHideTimer);
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&presses);
    if (hooked == this) {
        hooked = nullptr;
        hookedWindow = nullptr;
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (surface.Visible()) surface.Hide();
}

void DockOverflowPanel::ScheduleClose() {
    if (surface.Visible() && !leaving) SetTimer(surface.Handle(), kCloseTimer, 330, nullptr);
}

void DockOverflowPanel::KeepOpen() {
    KillTimer(surface.Handle(), kCloseTimer);
}

void DockOverflowPanel::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(1), brush.Put());
        context->PushAxisAlignedClip(D2D1::RectF(0, 4, width, height - 4), D2D1_ANTIALIAS_MODE_ALIASED);
        for (int i = 0; i < int(entries.size()); ++i) {
            float x = kMargin + (i % columns) * kCellWidth, y = kMargin + (i / columns) * kCellHeight - scroll;
            if (y > height || y + kCellHeight < 0) continue;
            auto press = presses.find(i);
            float grow = press != presses.end() ? press->second.scale.value : 1;
            float fade = press != presses.end() ? press->second.opacity.value : 1;
            float centre = x + kCellWidth / 2, size = 32 * grow, middle = y + 18 + 4;
            D2D1_RECT_F box = D2D1::RectF(centre - size / 2, middle - size / 2, centre + size / 2, middle + size / 2);
            if (auto* bitmap = Icons::Get(context, entries[i].source, int(32 * 1.1f * surface.Scale() + .5f), entries[i].identity))
                context->DrawBitmap(bitmap, box, fade, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            if (entries[i].running) {
                brush->SetColor(Ink(fade));
                context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(centre, y + 46), 2, 2), brush.Get());
            }
        }
        context->PopAxisAlignedClip();
    });
}

int DockOverflowPanel::HitTest(float x, float y) const {
    float column = (x - kMargin) / kCellWidth, row = (y - kMargin + scroll) / kCellHeight;
    if (column < 0 || column >= columns || row < 0) return -1;
    int index = int(row) * columns + int(column);
    return index < int(entries.size()) ? index : -1;
}

bool DockOverflowPanel::TrackOverflowPointer(float& x, float& y, auto& react) {
    if (leaving) return true;
    KeepOpen();
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int next = HitTest(x, y);
    if (next != hover) {
        if (hover >= 0) presses[hover].Leave();
        hover = next;
        if (hover >= 0) presses[hover].Enter();
        react();
    }
    return true;
}

void DockOverflowPanel::DragOverflowItem() {
    FrameClock::Instance().Run(&presses, [this](double seconds) {
        bool moving = false;
        for (auto& [index, press] : presses) {
            press.scale.Step(seconds);
            press.opacity.Step(seconds);
            moving = moving || press.scale.Moving() || press.opacity.Moving();
        }
        if (surface.Visible()) Render();
        return moving;
    });
}

void DockOverflowPanel::CheckOverflowBounds() {
    KillTimer(surface.Handle(), kCloseTimer);
    POINT at;
    GetCursorPos(&at);
    RECT window;
    GetWindowRect(surface.Handle(), &window);
    if (!PtInRect(&window, at) && !PtInRect(&anchor, at)) Close();
}

bool DockOverflowPanel::ReleaseOverflowItem(UINT& message, float& x, float& y, auto& react) {
    int at = HitTest(x, y);
    bool menu = message == WM_RBUTTONUP;
    if (!leaving && at >= 0 && (menu || at == down)) {
        down = -1;
        End();
        if (chosen) chosen(size_t(at), menu);
    } else if (down >= 0) {
        presses[down].Up(false);
        down = -1;
        react();
    }
    return true;
}

std::optional<bool> DockOverflowPanel::HandleOverflowEvents(UINT& message, WPARAM& wParam, float& x, float& y, auto& react) {
    switch (message) {
    case kOutsideMessage:
        Close();
        return true;
    case WM_TIMER:
        if (wParam == kCloseTimer) {
            CheckOverflowBounds();
        } else if (wParam == kHideTimer) {
            End();
        }
        return true;
    case WM_MOUSEMOVE: {
        return TrackOverflowPointer(x, y, react);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover >= 0) {
            presses[hover].Leave();
            hover = -1;
            react();
        }
        ScheduleClose();
        return true;
    case WM_MOUSEWHEEL:
        scroll = std::clamp(scroll - GET_WHEEL_DELTA_WPARAM(wParam) / float(WHEEL_DELTA) * kCellHeight, 0.f, scrollMost);
        Render();
        return true;
    }
    return std::nullopt;
}

bool DockOverflowPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    auto react = [this] {
        DragOverflowItem();
    };
    if (auto handled = HandleOverflowEvents(message, w, x, y, react)) return *handled;
    switch (message) {
    case WM_LBUTTONDOWN:
        down = HitTest(x, y);
        if (down >= 0 && !leaving) {
            presses[down].Down();
            react();
        }
        return true;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        return ReleaseOverflowItem(message, x, y, react);
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK DockOverflowPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hookedWindow, &window);
        // A press on the key closes it by the dock.
        if (!PtInRect(&window, data->pt) && !PtInRect(&hooked->anchor, data->pt)) PostMessageW(hookedWindow, kOutsideMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
