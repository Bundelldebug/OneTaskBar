#include "dock/WindowDrop.h"
#include "gfx/Colours.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <map>

#include "core/Com.h"
#include "core/Log.h"
#include "dock/Dock.h"
#include "gfx/FrameClock.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Motion.h"
#include "ui/Style.h"

namespace otb {

namespace {

float MonitorScale(HMONITOR monitor) {
    UINT x = 96, y = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) || !x) return 1;
    return x / 96.f;
}

void Panel(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F fill, D2D1_COLOR_F edge, float width) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(fill, brush.Put());
    if (!brush) return;
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    brush->SetColor(edge);
    float half = width / 2;
    context->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half), radius - half, radius - half),
        brush.Get(), width);
}

// The window rectangle that makes the visible frame (without the invisible resize borders) equal `visible`.
RECT Outer(HWND window, const RECT& visible) {
    RECT outer{}, frame{};
    if (!GetWindowRect(window, &outer) || IsIconic(window) || IsZoomed(window) ||
        FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
        return visible;
    return {visible.left - (frame.left - outer.left), visible.top - (frame.top - outer.top), visible.right + (outer.right - frame.right),
            visible.bottom + (outer.bottom - frame.bottom)};
}

bool Move(HWND window, const RECT& box) {
    return SetWindowPos(window, nullptr, box.left, box.top, std::max<LONG>(1, box.right - box.left), std::max<LONG>(1, box.bottom - box.top),
                        SWP_ASYNCWINDOWPOS | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

struct Glide {
    RECT from{}, to{}, visible{};
    double elapsed = 0, settled = -1;
};
std::map<HWND, Glide>& Glides() {
    static std::map<HWND, Glide> glides;
    return glides;
}

}  // namespace

RECT WindowDropPlan::OtherHalf() const {
    LONG middle = work.left + (work.right - work.left) / 2;
    return kind == Left ? RECT{middle, work.top, work.right, work.bottom} : RECT{work.left, work.top, middle, work.bottom};
}

WindowDropPlan WindowDropPlan::At(POINT point, Kind previous) {
    WindowDropPlan plan;
    HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return plan;
    plan.work = info.rcWork;
    plan.scale = MonitorScale(monitor);
    float width = float(plan.work.right - plan.work.left), height = float(plan.work.bottom - plan.work.top);
    if (width < 200 || height < 160 || !PtInRect(&plan.work, point)) return plan;
    float edge = std::min(width * .23f, 180 * plan.scale), hysteresis = 12 * plan.scale, x = float(point.x - plan.work.left);
    if (point.y > plan.work.bottom - 54 * plan.scale) {
        plan.kind = Cancel;
        return plan;
    }
    plan.kind = x < edge || (previous == Left && x < edge + hysteresis)                   ? Left
                : x > width - edge || (previous == Right && x > width - edge - hysteresis) ? Right
                                                                                           : Popup;
    if (plan.kind == Popup) {
        LONG w = LONG(std::lround(std::min(900 * plan.scale, width * .66f))), h = LONG(std::lround(std::min(650 * plan.scale, height * .72f)));
        LONG left = plan.work.left + (LONG(width) - w) / 2, top = plan.work.top + (LONG(height) - h) / 2;
        plan.bounds = {left, top, left + w, top + h};
    } else {
        LONG middle = plan.work.left + LONG(width) / 2;
        plan.bounds = plan.kind == Left ? RECT{plan.work.left, plan.work.top, middle, plan.work.bottom}
                                        : RECT{middle, plan.work.top, plan.work.right, plan.work.bottom};
    }
    return plan;
}

void WindowDropPreview::PlanDropArea(auto& plan, auto& pin, float& scale) {
    if (!plan.Valid()) {
        if (areaVisible) area->Hide();
        areaVisible = false;
        shown = plan.kind;
        return;
    }
    int gap = int(8 * scale + .5f);
    RECT next{plan.bounds.left + gap, plan.bounds.top + gap, plan.bounds.right - gap, plan.bounds.bottom - gap};
    if (areaVisible && shown == plan.kind && EqualRect(&next, &shownBounds)) return;
    if (!area) area.reset(new Surface(L"One TaskBar · window preview", true, true));
    area->Place(next.left, next.top, next.right - next.left, next.bottom - next.top);
    float a = area->Scale();
    D2D1_RECT_F box = D2D1::RectF(0, 0, (next.right - next.left) / a, (next.bottom - next.top) / a);
    area->SetGlassShape(box, 24);
    area->Draw([&](ID2D1DeviceContext* context) {
        Panel(context, box, 24, D2D1::ColorF(colour::kSnapPanel, 0x75 / 255.f), D2D1::ColorF(colour::kWhite, 0xDD / 255.f), 1.5f);
        float cx = box.right / 2, cy = box.bottom / 2;
        if (auto* bitmap = Icons::Get(context, DockIconSource(pin), int(52 * a + .5f), DockIconIdentity(pin)))
            context->DrawBitmap(bitmap, D2D1::RectF(cx - 26, cy - 51, cx + 26, cy + 1), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        float half = std::min(140.f, box.right / 2 - 8);
        draw::Label(context, pin.name, 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cx - half, cy + 15, cx + half, cy + 37),
                    D2D1::ColorF(colour::kWhite), false);
        const wchar_t* caption = plan.kind == WindowDropPlan::Popup   ? L"팝업으로 열기"
                                 : plan.kind == WindowDropPlan::Left ? L"왼쪽 분할 화면으로 열기"
                                                                     : L"오른쪽 분할 화면으로 열기";
        draw::Label(context, caption, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cx - half, cy + 43, cx + half, cy + 61),
                    D2D1::ColorF(colour::kWhite, 0xCC / 255.f), false);
    });
    area->Show();
    areaVisible = true;
    shown = plan.kind;
    shownBounds = next;
}

void WindowDropPreview::Update(const WindowDropPlan& plan, const Pin& pin) {
    if (plan.kind == WindowDropPlan::None) {
        Hide();
        return;
    }
    bool cancel = plan.kind == WindowDropPlan::Cancel;
    if (!hint) hint.reset(new Surface(L"One TaskBar · drag cancel", true, true));
    float s = plan.scale;
    int hintWidth = int(140 * s + .5f), hintHeight = int(34 * s + .5f);
    int hintX = plan.work.left + (plan.work.right - plan.work.left - hintWidth) / 2, hintY = plan.work.bottom - int(46 * s);
    if (!hintVisible || (shown == WindowDropPlan::Cancel) != cancel) {
        hint->Place(hintX, hintY, hintWidth, hintHeight);
        float h = hint->Scale();
        D2D1_RECT_F box = D2D1::RectF(0, 0, hintWidth / h, hintHeight / h);
        hint->SetGlassShape(box, 17);
        hint->Draw([&](ID2D1DeviceContext* context) {
            Panel(context, box, 17, D2D1::ColorF(colour::kSnapHint, 0x9A / 255.f), cancel ? D2D1::ColorF(colour::kWhite) : D2D1::ColorF(colour::kWhite, 0x60 / 255.f), 1);
            draw::Label(context, L"×  취소 · Esc", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, D2D1::ColorF(colour::kWhite), false);
        });
        hint->Show();
        hintVisible = true;
    }
    return PlanDropArea(plan, pin, s);
}

void WindowDropPreview::Hide() {
    if (area && areaVisible) area->Hide();
    if (hint && hintVisible) hint->Hide();
    areaVisible = hintVisible = false;
    shown = WindowDropPlan::None;
}

bool CanArrangeWindow(HWND window) { return window && IsWindow(window) && (GetWindowLongW(window, GWL_STYLE) & WS_THICKFRAME) != 0; }

static void AnimateWindowDrop(double& seconds, auto& glides, auto& at) {
    HWND window = at->first;
    Glide& glide = at->second;
    bool done = !IsWindow(window);
    if (!done && glide.settled >= 0) {
        // The frame can differ once the window is restored: one correction.
        glide.settled += seconds;
        if (glide.settled >= .035) {
            RECT corrected = Outer(window, glide.visible);
            if (!EqualRect(&corrected, &glide.to)) Move(window, corrected);
            done = true;
        }
    } else if (!done) {
        // A moment for a restore to happen before the starting rectangle is read.
        double before = glide.elapsed;
        glide.elapsed += seconds;
        if (glide.elapsed >= .035) {
            if (before < .035) {
                GetWindowRect(window, &glide.from);
                glide.to = Outer(window, glide.visible);
            }
            double t = style::Animations() ? std::min(1.0, (glide.elapsed - .035) / .18) : 1.0;
            double ease = t >= 1 ? 1.0 : SpringPosition(t, 1);
            auto mix = [ease](LONG a, LONG b) { return LONG(std::lround(a + (b - a) * ease)); };
            RECT box{mix(glide.from.left, glide.to.left), mix(glide.from.top, glide.to.top), mix(glide.from.right, glide.to.right),
                     mix(glide.from.bottom, glide.to.bottom)};
            if (!Move(window, box)) {
                Log("window-drop", "window could not be moved " + std::to_string(GetLastError()));
                done = true;
            }
            if (t >= 1) glide.settled = 0;
        }
    }
    at = done ? glides.erase(at) : std::next(at);
}

void ArrangeWindowTo(HWND window, const RECT& visible) {
    if (!IsWindow(window)) return;
    if (IsIconic(window) || IsZoomed(window)) {
        // Restored straight into the new place (placements are in workspace coordinates).
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromRect(&visible, MONITOR_DEFAULTTONEAREST), &info);
        WINDOWPLACEMENT placement{sizeof(placement)};
        placement.flags = WPF_ASYNCWINDOWPLACEMENT;
        placement.showCmd = SW_SHOWNORMAL;
        placement.rcNormalPosition = visible;
        OffsetRect(&placement.rcNormalPosition, info.rcMonitor.left - info.rcWork.left, info.rcMonitor.top - info.rcWork.top);
        SetWindowPlacement(window, &placement);
    }
    Glide glide;
    glide.visible = visible;
    Glides()[window] = glide;
    static int key = 0;
    FrameClock::Instance().Run(&key, [](double seconds) {
        auto& glides = Glides();
        for (auto at = glides.begin(); at != glides.end();) {
            AnimateWindowDrop(seconds, glides, at);
        }
        return !glides.empty();
    });
}

}  // namespace otb
