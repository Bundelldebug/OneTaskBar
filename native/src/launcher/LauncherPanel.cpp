#include "launcher/LauncherPanel.h"

#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Material.h"

namespace otb {

namespace {
constexpr UINT kCloseMessage = WM_APP + 52;
constexpr double kAppearSeconds = .23, kLeaveSeconds = .145;
LauncherPanel* hooked = nullptr;

// PanelMorph.Smooth: smoothstep of x between a and b.
double Smooth(double a, double b, double x) {
    double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
}  // namespace

LauncherPanel::LauncherPanel(const wchar_t* title, float radius, Style style) : surface(title, false, true), radius(radius), style(style) {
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

D2D1_POINT_2F LauncherPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    // LauncherPlacement.Fit: centred, its bottom on the work area's.
    return D2D1::Point2F(work.left + (work.right - work.left - w) / 2, work.bottom - h);
}

void LauncherPanel::Place() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float s = surface.Scale();
    float sw = (info.rcMonitor.right - info.rcMonitor.left) / s, sh = (info.rcMonitor.bottom - info.rcMonitor.top) / s;
    float left = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / s), top = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / s);
    float right = std::min(sw, (info.rcWork.right - info.rcMonitor.left) / s);
    float bottom = std::min(sh, (info.rcWork.bottom - info.rcMonitor.top) / s);
    // Above the dock band (68 DIP), 16 / 8 DIP in from the work area (LauncherPlacement.Fit).
    bottom = std::min(bottom, sh - 68);
    float insetX = std::min(16.f, std::max(0.f, (right - left) / 8)), insetY = std::min(8.f, std::max(0.f, (bottom - top) / 8));
    D2D1_RECT_F work = D2D1::RectF(left + insetX, top + insetY, right - insetX, bottom - insetY);
    D2D1_SIZE_F preferred = Preferred();
    width = std::min(preferred.width, std::max(1.f, work.right - work.left));
    height = std::min(preferred.height, std::max(1.f, work.bottom - work.top));
    D2D1_POINT_2F at = Position(width, height, sw, sh, work);
    surface.Place(info.rcMonitor.left + int(at.x * s + .5f), info.rcMonitor.top + int(at.y * s + .5f), int(width * s + .5f), int(height * s + .5f));
    surface.SetInputArea(D2D1::RectF(0, 0, width, height));
    DrawGlass(D2D1::RectF(0, 0, width, height));
}

void LauncherPanel::Replace() {
    if (!surface.Visible()) return;
    Place();
    Render();
}

void LauncherPanel::DrawGlass(const D2D1_RECT_F& shape) {
    surface.SetGlassShape(shape, radius);
    surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, shape, radius); });
}

void LauncherPanel::Open() {
    if (surface.Visible() && !closing) return;
    bool reopening = surface.Visible() && closing;
    closing = false;
    leave = -1;
    ULONGLONG began = GetTickCount64();
    if (!reopening) {
        Load();
        Place();
        ResetPresses();
        if (style == Style::Launcher) {
            // LauncherMotion.Run(opening): from .985, 7 DIP lower and 15 % opacity.
            opacity.value = .15f;
            scale.value = .985f;
            shift.value = 7;
        } else {
            appear = 0;
        }
    }
    if (style == Style::Launcher) {
        opacity.Start(1, .2, 1);
        scale.Start(1, .28, 1);
        shift.Start(0, .28, 1);
    } else if (reopening) {
        appear = 1;
        surface.SetContentMotion(1, 1, .5f, .5f, 0);
    }
    Render();
    StepMotion(0);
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
    if (style == Style::Launcher) {
        // LauncherMotion.Run(closing): 160 ms to 0 opacity, .99 and 7 DIP lower.
        opacity.Start(0, .16, 1);
        scale.Start(.99f, .16, 1);
        shift.Start(7, .16, 1);
    } else {
        if (appear < 1) {
            // Closing during the opening: the glass is finished at once, as PanelMorph.Finish.
            appear = 1;
            DrawGlass(D2D1::RectF(0, 0, width, height));
            surface.SetPlateOpacity(1);
            surface.SetBackdropOpacity(1);
        }
        leave = 0;
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate();
}

void LauncherPanel::HideNow() {
    if (!surface.Visible()) return;
    FrameClock::Instance().Stop(this);
    closing = false;
    leave = -1;
    appear = 1;
    surface.Hide();
    surface.SetContentMotion(1, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
}

// One frame of the panel's own motion; true while it moves.
bool LauncherPanel::StepMotion(double seconds) {
    if (style == Style::Launcher) {
        opacity.Step(seconds);
        scale.Step(seconds);
        shift.Step(seconds);
        surface.SetContentMotion(opacity.value, scale.value, .5f, 1, shift.value);
        return opacity.Moving() || scale.Moving() || shift.Moving();
    }
    if (leave >= 0) {
        // Motion.Launcher(closing): Smooth tween to .985, 12 DIP lower and transparent in 145 ms.
        leave = std::min(1.0, leave + seconds / kLeaveSeconds);
        float k = float(SpringPosition(leave, 1));
        surface.SetContentMotion(1 - k, 1 - .015f * k, .5f, 1, 12 * k);
        return leave < 1;
    }
    if (appear < 1 || seconds == 0) {
        appear = std::min(1.0, appear + seconds / kAppearSeconds);
        double t = appear;
        float k = float(SpringPosition(t, .88));
        // PanelMorph.Appear: 3 % in at the sides, the top 8 % lower (PopFromTop false).
        float insetX = width * .03f, insetY = height * .04f * 2;
        D2D1_RECT_F shape = D2D1::RectF(insetX * (1 - k), insetY * (1 - k), width - insetX * (1 - k), height);
        DrawGlass(shape);
        float glass = float(Smooth(0, .7, t)), arrive = float(Smooth(.05, 1, t));
        surface.SetPlateOpacity(glass);
        surface.SetBackdropOpacity(glass);
        surface.SetContentMotion(arrive, .975f + .025f * arrive, .5f, .5f, 0);
        return appear < 1;
    }
    return false;
}

void LauncherPanel::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = StepMotion(seconds);
        bool pressing = false;
        for (auto& [id, press] : presses) {
            press.Step(seconds);
            pressing = pressing || press.Moving();
        }
        if (pressing) Render();
        moving = moving || pressing;
        if (!moving && closing) {
            closing = false;
            leave = -1;
            surface.Hide();
            surface.SetContentMotion(1, 1, .5f, .5f, 0);
            if (hooked == this) hooked = nullptr;
        }
        return moving;
    });
}

void LauncherPanel::Render() {
    spots.clear();
    surface.Draw([&](ID2D1DeviceContext* context) { Content(context); });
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
    if ((message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) && !closing &&
        Pointer(message, GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s))
        return true;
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
        return Extra(message, w, l, result) || true;
    case WM_LBUTTONUP: {
        int was = down, at = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        down = kNone;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        if (was != kNone && !Plain(was)) {
            presses[was].Up(was == at);
            Animate();
        }
        if (was != kNone && was == at) Pressed(at);
        Extra(message, w, l, result);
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
        if (LOWORD(w) == WA_INACTIVE && Visible() && !keepOnDeactivate) {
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
    if (code == HC_ACTION && hooked && !keepOnDeactivate && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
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
