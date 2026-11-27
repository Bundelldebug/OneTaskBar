#include "launcher/LauncherPanel.h"

#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Material.h"

namespace otb {

namespace {
constexpr UINT kCloseMessage = WM_APP + 52;
LauncherPanel* hooked = nullptr;
}  // namespace

LauncherPanel::LauncherPanel(const wchar_t* title, float radius) : surface(title, false, true), radius(radius) {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
}

LauncherPanel::~LauncherPanel() {
    FrameClock::Instance().Stop(this);
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

void LauncherPanel::Toggle() {
    if (Visible()) Close();
    else Open();
}

void LauncherPanel::Place() {
    // LauncherPlacement.Fit: centred on the screen above the dock band (68 DIP), 16 / 8 DIP in from the work area.
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float s = surface.Scale();
    float sw = (info.rcMonitor.right - info.rcMonitor.left) / s, sh = (info.rcMonitor.bottom - info.rcMonitor.top) / s;
    float left = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / s), top = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / s);
    float right = std::min(sw, (info.rcWork.right - info.rcMonitor.left) / s);
    float bottom = std::min(sh, (info.rcWork.bottom - info.rcMonitor.top) / s);
    bottom = std::min(bottom, sh - 68);
    float insetX = std::min(16.f, std::max(0.f, (right - left) / 8)), insetY = std::min(8.f, std::max(0.f, (bottom - top) / 8));
    left += insetX;
    right -= insetX;
    top += insetY;
    bottom -= insetY;
    D2D1_SIZE_F preferred = Preferred();
    width = std::min(preferred.width, std::max(1.f, right - left));
    height = std::min(preferred.height, std::max(1.f, bottom - top));
    float x = left + (right - left - width) / 2, y = bottom - height;
    surface.Place(info.rcMonitor.left + int(x * s + .5f), info.rcMonitor.top + int(y * s + .5f), int(width * s + .5f), int(height * s + .5f));
    surface.SetGlassShape(D2D1::RectF(0, 0, width, height), radius);
    surface.SetInputArea(D2D1::RectF(0, 0, width, height));
}

void LauncherPanel::Open() {
    if (surface.Visible() && !closing) return;
    ULONGLONG began = GetTickCount64();
    bool reopening = surface.Visible() && closing;
    closing = false;
    if (!reopening) {
        Load();
        Place();
        ResetPresses();
        opacity.value = .15f;
        scale.value = .985f;
        shift.value = 7;
    }
    opacity.Start(1, .2, 1);
    scale.Start(1, .28, 1);
    shift.Start(0, .28, 1);
    Render();
    surface.SetContentMotion(opacity.value, scale.value, .5f, 1, shift.value);
    surface.Show();
    SetForegroundWindow(surface.Handle());
    Log("panel", "open " + std::to_string(GetTickCount64() - began) + " ms");
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &LauncherPanel::OutsideHook, GetModuleHandleW(nullptr), 0);
    Animate();
}

void LauncherPanel::Close() {
    if (!surface.Visible() || closing) return;
    closing = true;
    opacity.Start(0, .16, 1);
    scale.Start(.99f, .16, 1);
    shift.Start(7, .16, 1);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate();
}

void LauncherPanel::HideNow() {
    if (!surface.Visible()) return;
    FrameClock::Instance().Stop(this);
    closing = false;
    surface.Hide();
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
}

void LauncherPanel::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        opacity.Step(seconds);
        scale.Step(seconds);
        shift.Step(seconds);
        surface.SetContentMotion(opacity.value, scale.value, .5f, 1, shift.value);
        bool pressing = false;
        for (auto& [id, press] : presses) {
            press.Step(seconds);
            pressing = pressing || press.Moving();
        }
        if (pressing) Render();
        bool moving = opacity.Moving() || scale.Moving() || shift.Moving() || pressing;
        if (!moving && closing) {
            closing = false;
            surface.Hide();
            if (hooked == this) hooked = nullptr;
        }
        return moving;
    });
}

void LauncherPanel::Render() {
    spots.clear();
    surface.Draw([&](ID2D1DeviceContext* context) {
        material::GlassPlate(context, D2D1::RectF(0, 0, width, height), radius);
        Content(context);
    });
}

void LauncherPanel::Press(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
    spots.push_back(SpotRect{rect, id});
    auto found = presses.find(id);
    if (found == presses.end() || found->second.AtRest()) {
        body();
        return;
    }
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    float s = found->second.scale.value;
    D2D1_POINT_2F centre = D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    context->SetTransform(D2D1::Matrix3x2F::Scale(s, s, centre) * outer);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                              found->second.opacity.value),
                       nullptr);
    body();
    context->PopLayer();
    context->SetTransform(outer);
}

int LauncherPanel::HitTest(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

bool LauncherPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface.Scale();
    switch (message) {
    case WM_MOUSEMOVE: {
        if (closing) return true;
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        if (next != kNone && (Plain(next) || !Enabled(next))) next = kNone;
        if (next != hover) {
            if (hover != kNone) presses[hover].Leave();
            hover = next;
            if (hover != kNone) presses[hover].Enter();
            Animate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != kNone) {
            presses[hover].Leave();
            hover = kNone;
            Animate();
        }
        return true;
    case WM_LBUTTONDOWN:
        if (closing) return true;
        down = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        if (down != kNone && !Enabled(down)) down = kNone;
        if (down != kNone) {
            SetCapture(surface.Handle());
            if (!Plain(down)) {
                presses[down].Down();
                Animate();
            }
        }
        return true;
    case WM_LBUTTONUP: {
        int was = down, at = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        down = kNone;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        if (was != kNone && !Plain(was)) {
            presses[was].Up(was == at);
            Animate();
        }
        if (was != kNone && was == at) Pressed(at);
        return true;
    }
    case WM_MOUSEWHEEL:
        Wheel(GET_WHEEL_DELTA_WPARAM(w));
        return true;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) {
            if (!Back()) Close();
            return true;
        }
        return Extra(message, w, l, result);
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && Visible()) {
            POINT cursor;
            GetCursorPos(&cursor);
            RECT box;
            GetWindowRect(surface.Handle(), &box);
            if (!PtInRect(&box, cursor) && !(ownedArea && ownedArea(cursor))) Close();
        }
        return false;
    case kCloseMessage:
        Close();
        return true;
    default:
        return Extra(message, w, l, result);
    }
}

LRESULT CALLBACK LauncherPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hooked->surface.Handle(), &window);
        bool inside = PtInRect(&window, data->pt);
        bool owned = hooked->ownedArea && hooked->ownedArea(data->pt);
        if (!inside && !owned) PostMessageW(hooked->surface.Handle(), kCloseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
