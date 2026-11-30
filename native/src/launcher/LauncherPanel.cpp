#include "launcher/LauncherPanel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/GlassMenu.h"
#include "ui/FluidLook.h"
#include "ui/Material.h"
#include "ui/Readability.h"
#include "ui/Style.h"
#include "ui/TileOptics.h"
#include "ui/Refraction.h"

namespace otb {

namespace {
constexpr UINT kCloseMessage = WM_APP + 52;
constexpr UINT_PTR kReadTimer = 91;
constexpr double kAppearSeconds = .23, kLeaveSeconds = .145, kReplaceSeconds = .32;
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
    FrameClock::Instance().Stop(unfold.get());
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
    HMONITOR monitor = topSide ? style::DockMonitor() : style::PanelMonitor();
    surface.UseMonitorDpi(monitor);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float s = surface.Scale();
    float sw = (info.rcMonitor.right - info.rcMonitor.left) / s, sh = (info.rcMonitor.bottom - info.rcMonitor.top) / s;
    float left = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / s), top = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / s);
    float right = std::min(sw, (info.rcWork.right - info.rcMonitor.left) / s);
    float bottom = std::min(sh, (info.rcWork.bottom - info.rcMonitor.top) / s);
    // Above the dock band (68 DIP at 100 %), 16 / 8 DIP in from the work area (LauncherPlacement.Fit).
    // For a dock at the top everything is computed upside down (the work area's foot becomes the top) and turned back.
    bool mirrored = style::DockAtTop() && Mirrors() && !topSide;
    if (mirrored) {
        float foot = bottom;
        top = std::max(0.f, sh - foot);
        bottom = sh;
    }
    if (style::dockEdge == 0) left = std::max(left, style::DockReserved());
    else if (style::dockEdge == 2) right = std::min(right, sw - style::DockReserved());
    else bottom = std::min(bottom, sh - style::DockReserved());
    float insetX = std::min(16.f, std::max(0.f, (right - left) / 8)), insetY = std::min(8.f, std::max(0.f, (bottom - top) / 8));
    D2D1_RECT_F work = D2D1::RectF(left + insetX, top + insetY, right - insetX, bottom - insetY);
    D2D1_SIZE_F preferred = Preferred();
    width = std::min(preferred.width, std::max(1.f, work.right - work.left));
    height = std::min(preferred.height, std::max(1.f, work.bottom - work.top));
    D2D1_POINT_2F at = Position(width, height, sw, sh, work);
    if (mirrored) at.y = sh - at.y - height;
    if (style::DockVertical() && Mirrors() && !topSide)
        at = D2D1::Point2F(style::dockEdge == 0 ? work.left : work.right - width, std::clamp(at.y, work.top, work.bottom - height));
    if (topSide) at = D2D1::Point2F(topSide == 1 ? 8.f : std::max(0.f, sw - width - 8), 30.f);
    // OpenReplacing: when the outline taken over has the same sides, the window keeps room above (and below) the panel
    // for it until the panel is placed again; the input area stays the panel.
    originY = 0;
    replacing = false;
    float windowTop = at.y, tall = height;
    if (replacePending) {
        replacePending = false;
        float ox = (replaceScreen.left - info.rcMonitor.left) / s, oy = (replaceScreen.top - info.rcMonitor.top) / s;
        float ow = (replaceScreen.right - replaceScreen.left) / s, oh = (replaceScreen.bottom - replaceScreen.top) / s;
        if (std::abs(ox - at.x) < 1.5f && std::abs(ow - width) < 1.5f && oh > 0) {
            originY = std::max(0.f, at.y - oy);
            windowTop = at.y - originY;
            tall = std::max(height + originY, oy + oh - windowTop);
            replaceFrom = D2D1::RectF(0, oy - at.y, width, oy + oh - at.y);
            replacing = true;
        }
    }
    frameHeight = tall;
    surface.Place(info.rcMonitor.left + int(at.x * s + .5f), info.rcMonitor.top + int(windowTop * s + .5f), int(width * s + .5f), int(tall * s + .5f));
    surface.SetInputArea(D2D1::RectF(0, originY, width, originY + height));
    panelScreen.left = info.rcMonitor.left + int(at.x * s + .5f);
    panelScreen.top = info.rcMonitor.top + int(at.y * s + .5f);
    panelScreen.right = panelScreen.left + int(width * s + .5f);
    panelScreen.bottom = panelScreen.top + int(height * s + .5f);
    // Read before the panel shows: only the screen outside it is looked at.
    if (!surface.Visible()) Read(true);
    DrawGlass(D2D1::RectF(0, 0, width, height));
}

bool LauncherPanel::Read(bool fresh) {
    if (fresh) brightness = -1;
    int level = PlainTint() ? -1 : 0;
    if (style::Fluid() && !PlainTint()) {
        double now = readability::Around(panelScreen, surface.Scale());
        // Small changes are ignored (LiquidReadability.Hysteresis).
        if (now < 0 || (brightness >= 0 && std::abs(now - brightness) < .045)) return false;
        brightness = now;
        level = readability::Level(now);
    }
    bool changed = level != legibility;
    legibility = level;
    return changed;
}

void LauncherPanel::Replace() {
    if (!surface.Visible()) return;
    Place();
    Render();
}

void LauncherPanel::DrawGlass(const D2D1_RECT_F& panel) {
    // Panel DIPs; the window may have room above the panel (originY).
    D2D1_RECT_F shape = D2D1::RectF(panel.left, panel.top + originY, panel.right, panel.bottom + originY);
    surface.SetGlassShape(shape, radius);
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        D2D1_COLOR_F solid{};
        if (!style::Fluid() && SolidPlate(solid)) {
            Com<ID2D1SolidColorBrush> fill;
            context->CreateSolidColorBrush(solid, fill.Put());
            context->FillRoundedRectangle(D2D1::RoundedRect(shape, radius, radius), fill.Get());
            return;
        }
        surface.SetBackdropHidden(!Blurred());
        if (!TunedPlate(context, shape, radius)) material::GlassPlate(context, shape, radius, true, legibility);
        refraction::Draw(context, rimStill.Get(), shape);
        Lights(context, shape, radius);
    });
}

void LauncherPanel::Lights(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner) {
    if (lit < 0 || style::Light()) return;
    if (style::Fluid()) {
        double t = std::min(1.0, lit / optics::kPulseSeconds);
        fluid_look::Rim(context, box, corner, 2, float(lit) * 1.4f, float(1 - t * t));
        return;
    }
    optics::Pulse(context, box, corner, lit);
}

// One frame of the opening lights; true while they run.
bool LauncherPanel::StepLights(double seconds) {
    if (lit < 0) return false;
    lit += seconds;
    bool over = lit >= optics::kPulseSeconds || closing;
    if (over) lit = -1;
    // The unfold and the replace draw the glass each frame themselves.
    if (!(budded && bloom >= 0) && !(replacing && appear < 1)) DrawGlass(D2D1::RectF(0, 0, width, height));
    return !over;
}

void LauncherPanel::Motion(float opacity, float scale, float originX, float originYFraction, float shift) {
    // The content layer covers the window: its origin and shift are taken from the panel inside it.
    float tall = std::max(1.f, frameHeight);
    surface.SetContentMotion(opacity, scale, originX, (originY + originYFraction * height) / tall, shift + originY);
}

void LauncherPanel::BeginUnfold() {
    bud = Bud{};
    if (!budPlan || !budPlan(this, bud)) bud = Bud{};
    if (!IsRectEmpty(&morphFrom)) {
        // The dock part stays as it was given up; only the outline starts from the replaced panel.
        bud.source = morphFrom;
        bud.sheet = true;
    }
    if (!unfold) unfold = std::make_unique<FluidUnfold>();
    FrameClock::Instance().Stop(unfold.get());
    budded = true;
    // The unfold moves the content itself. A fade left from a close without one would otherwise be applied again by
    // the next frame of the panel's own motion, leaving only its glass on the screen.
    opacity = Tween{};
    scale = Tween{};
    shift = Tween{};
    shift.from = shift.to = shift.value = 0;
    bloom = 0;
    arriving = -1;
    orbSpun = 0;
    orbMorph = -1;
    rising = false;
    rise = -1;
    appear = 1;
    surface.SetPlateOpacity(0);
    surface.SetBackdropOpacity(0);
    unfold->light = [this](ID2D1DeviceContext* context, const D2D1_RECT_F& box, float corner) { Lights(context, box, corner); };
    // The ring waits where what it will become is going to be (Open has drawn the content once).
    D2D1_RECT_F element{};
    float corner = 0;
    orbAt = D2D1::Point2F(width / 2, 34);
    if (OrbTarget(element, corner) && element.right > element.left && element.bottom > element.top)
        orbAt = D2D1::Point2F((element.left + element.right) / 2, (element.top + element.bottom) / 2);
    // A splitting panel's ring waits where its first element is.
    if (Splits() && !elements.empty()) {
        const D2D1_RECT_F& first = elements.begin()->second;
        orbAt = D2D1::Point2F((first.left + first.right) / 2, (first.top + first.bottom) / 2);
    }
    unfold->waitAt = orbAt;
    unfold->Begin(panelScreen, radius, bud.take || bud.sheet ? &bud : nullptr, legibility);
    ShowUnfoldFrame();
}

void LauncherPanel::ShowUnfoldFrame() {
    float taken = unfold->Frame(bloom);
    // A part another panel already took stays taken while this one opens.
    if (bud.take) bud.take(bud.carried && !closing ? 1.f : taken);
    float front = unfold->Wave(bloom);
    Motion(front < 0 ? 0.f : 1.f, 1, .5f, .5f, 0);
    if (!closing && front >= 0 && arriving < 0) arriving = 0;
    if (front >= 0 && (front < 1 || wave < 1)) {
        wave = front < 1 ? front : 2;
        Render();
    }
}

bool LauncherPanel::StepUnfold(double seconds) {
    if (closing) {
        folding += seconds;
        if (folding >= foldSpan) {
            // Gone at once: were the panel left closing while something else still moved, reopening it would find
            // neither an unfold to go on with nor its glass.
            HideNow();
            return false;
        }
        bloom = foldFrom * (1 - folding / foldSpan);
        ShowUnfoldFrame();
        return true;
    }
    bloom = std::min(FluidUnfold::kTotal, bloom + seconds);
    ShowUnfoldFrame();
    if (bloom < FluidUnfold::kTotal) return true;
    // The outline has arrived: the panel takes its own glass back.
    bloom = -1;
    if (wave < 1) {
        wave = 2;
        Render();
    }
    bud.carried = false;
    if (bud.take) bud.take(1);
    Motion(1, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    // The outline window goes a few frames later: the compositor shows the plate after the call, and hiding at once left
    // a frame with neither.
    // By the clock: the frame clock runs a copy of each step, so a count kept in the step itself would be lost.
    FrameClock::Instance().Run(unfold.get(), [this, since = GetTickCount64()](double) {
        if (GetTickCount64() - since < 60) return true;
        unfold->Hide();
        surface.Resample();
        return false;
    });
    return false;
}

void LauncherPanel::EndUnfold(bool release) {
    if (!budded) return;
    budded = false;
    bloom = -1;
    wave = 2;
    FrameClock::Instance().Stop(unfold.get());
    unfold->Hide();
    if (release && bud.release) bud.release();
    bud = Bud{};
}

void LauncherPanel::OpenReplacing(LauncherPanel& old) {
    rimStill.Reset();
    topNext = old.topSide;
    style::Reload();
    if (style::Fluid() && style::Animations() && old.surface.Visible()) {
        // The Fluid UI carries the dock part over: this panel unfolds from it while the old one goes at once.
        old.bud.take = nullptr;
        old.bud.release = nullptr;
        old.keepOnce = true;
        morphFrom = old.panelScreen;
        Open();
        morphFrom = RECT{};
        old.HideNow();
        return;
    }
    // PanelMorph (taking the other panel's outline over) is 9.5's.
    if (!old.surface.Visible() || style == Style::Launcher || !style::Glass95() || !style::Animations()) {
        old.HideNow();
        Open();
        return;
    }
    RECT box;
    GetWindowRect(old.surface.Handle(), &box);
    float os = old.surface.Scale();
    replaceScreen = RECT{box.left, box.top + LONG(old.originY * os + .5f), box.right, box.top + LONG((old.originY + old.height) * os + .5f)};
    if (Visible()) HideNow();
    replacePending = true;
    Open();
    replacePending = false;
    old.FadeAway();
    // Old's picture lies above the new glass, as the C# adorner does.
    SetWindowPos(old.surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void LauncherPanel::FadeAway() {
    // The replaced panel: its glass goes at once (the new panel's takes its place); its content fades over 160 ms.
    if (!surface.Visible()) return;
    KillTimer(surface.Handle(), kReadTimer);
    closing = false;
    leave = -1;
    appear = 1;
    fade = 0;
    surface.SetPlateOpacity(0);
    surface.SetBackdropOpacity(0);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    Animate();
}

void LauncherPanel::Open() {
    if (surface.Visible() && !closing) return;
    bool reopening = surface.Visible() && closing;
    closing = false;
    leave = -1;
    ULONGLONG began = GetTickCount64();
    style::Reload();
    keepOnce = false;
    topSide = topNext;
    topNext = 0;
    // Under the top bar there is no dock part to unfold from.
    bool unfolds = style::Fluid() && style::Animations() && !topSide;
    if (reopening && budded) {
        // Turned around on the way back: it goes on from where it stands.
        if (bloom < 0) bloom = 0;
        unfolds = false;
    }
    if (!reopening) {
        rising = !replacePending && (style == Style::Rise || (style == Style::Appear && !style::Glass95()));
        rise = rising && style::Animations() ? 0 : -1;
        Load();
        Place();
        ResetPresses();
        EndUnfold(false);
        if (unfolds) {
            rising = false;
            rise = -1;
            appear = 1;
        } else if (style == Style::Launcher) {
            // LauncherMotion.Run(opening): from .985, 7 DIP lower and 15 % opacity.
            opacity.value = .15f;
            scale.value = .985f;
            shift.value = 7;
        } else {
            appear = rising || !style::Animations() ? 1 : 0;
        }
    }
    if (budded || (unfolds && !reopening)) {
        // The unfold moves the content itself.
    } else if (style == Style::Launcher) {
        opacity.Start(1, .2, 1);
        scale.Start(1, .28, 1);
        shift.Start(0, .28, 1);
    } else if (reopening) {
        appear = 1;
        rise = -1;
        Motion(1, 1, .5f, .5f, 0);
    }
    // The lights of liquid glass, from where the pointer is along the panel.
    float blur = 0, saturation = 1;
    lit = !reopening && style::Animations() && style::LiquidBackdrop(false, blur, saturation) ? 0 : -1;
    POINT pointer{};
    GetCursorPos(&pointer);
    LONG across = std::max<LONG>(1, panelScreen.right - panelScreen.left);
    litFrom = std::clamp(float(pointer.x - panelScreen.left) / float(across), 0.f, 1.f);
    if (!reopening) {
        // The band behind the edge is read while the panel is not on the screen yet.
        D2D1_COLOR_F solid{};
        rimStill.Reset();
        if (refraction::Enabled() && !PlainTint() && !SolidPlate(solid))
            rimStill = refraction::Still(panelScreen, radius * surface.Scale(), surface.Scale(), !style::Day(), true);
    }
    Render();
    if (unfolds && !reopening) BeginUnfold();
    else StepMotion(0);
    surface.Show();
    // The content stays over the unfolding outline.
    if (budded) SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(surface.Handle());
    if (style::Fluid()) SetTimer(surface.Handle(), kReadTimer, 2000, nullptr);
    Log("panel", "open " + std::to_string(GetTickCount64() - began) + " ms");
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &LauncherPanel::OutsideHook, GetModuleHandleW(nullptr), 0);
    Animate();
}

void LauncherPanel::Close() {
    if (!surface.Visible() || closing) return;
    if (!style::Animations()) {
        HideNow();
        return;
    }
    Leaving();
    closing = true;
    KillTimer(surface.Handle(), kReadTimer);
    if (budded) {
        // The same steps backwards from where they stand, faster.
        foldFrom = bloom < 0 ? FluidUnfold::kBack : std::min(bloom, FluidUnfold::kBack);
        foldSpan = std::max(.06, FluidUnfold::kCloseSeconds * foldFrom / FluidUnfold::kBack);
        folding = 0;
        FrameClock::Instance().Stop(unfold.get());
        // Closing goes back into the dock, whatever the panel opened out of.
        if (bud.sheet) {
            Bud part{};
            if (budPlan && budPlan(this, part)) bud.source = part.source;
            bud.sheet = false;
            unfold->Begin(panelScreen, radius, bud.take ? &bud : nullptr, legibility);
        } else if (bloom < 0) {
            unfold->Begin(panelScreen, radius, bud.take ? &bud : nullptr, legibility);
        }
        bloom = foldFrom;
        surface.SetPlateOpacity(0);
        surface.SetBackdropOpacity(0);
        SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ShowUnfoldFrame();
    } else if (style == Style::Launcher) {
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
        rise = -1;
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate();
}

void LauncherPanel::HideNow() {
    if (!surface.Visible()) return;
    if (!closing) Leaving();
    KillTimer(surface.Handle(), kReadTimer);
    FrameClock::Instance().Stop(this);
    EndUnfold(true);
    keepOnce = false;
    fade = -1;
    replacing = false;
    closing = false;
    leave = -1;
    appear = 1;
    rise = -1;
    surface.Hide();
    Motion(1, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(1);
    surface.SetBackdropOpacity(1);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
}

// One frame of the panel's own motion; true while it moves.
bool LauncherPanel::StepMotion(double seconds) {
    if (budded && (bloom >= 0 || closing)) return bloom >= 0 && StepUnfold(seconds);
    if (fade >= 0) {
        fade = std::min(1.0, fade + seconds / kReplaceSeconds);
        float gone = float(Smooth(0, .5, fade));
        Motion(1 - gone, 1 - .035f * gone, .5f, .5f, 0);
        if (fade < 1) return true;
        fade = -1;
        surface.Hide();
        Motion(1, 1, .5f, .5f, 0);
        surface.SetPlateOpacity(1);
        surface.SetBackdropOpacity(1);
        return false;
    }
    if (replacing && appear < 1) {
        // PanelMorph.Replace (Legacy, glass not faded): the outline springs from the old one (.88), the content fades in
        // from 32 % and grows from .975.
        appear = std::min(1.0, appear + seconds / kReplaceSeconds);
        double t = appear;
        float k = float(SpringPosition(t, .88));
        D2D1_RECT_F shape = D2D1::RectF(replaceFrom.left + (0 - replaceFrom.left) * k, replaceFrom.top + (0 - replaceFrom.top) * k,
                                        replaceFrom.right + (width - replaceFrom.right) * k, replaceFrom.bottom + (height - replaceFrom.bottom) * k);
        DrawGlass(shape);
        surface.SetPlateOpacity(1);
        surface.SetBackdropOpacity(1);
        float arrive = float(Smooth(.32, 1, t));
        Motion(arrive, .975f + .025f * arrive, .5f, .5f, 0);
        if (appear >= 1) DrawGlass(D2D1::RectF(0, 0, width, height));
        return appear < 1;
    }
    if (style == Style::Launcher) {
        opacity.Step(seconds);
        scale.Step(seconds);
        shift.Step(seconds);
        Motion(opacity.value, scale.value, .5f, 1, shift.value);
        return opacity.Moving() || scale.Moving() || shift.Moving();
    }
    if (leave >= 0) {
        // Motion.Launcher(closing): Smooth tween to .985, 12 DIP lower and transparent in 145 ms.
        leave = std::min(1.0, leave + seconds / kLeaveSeconds);
        float k = float(SpringPosition(leave, 1));
        Motion(1 - k, 1 - .015f * k, .5f, 1, 12 * k);
        return leave < 1;
    }
    if (rising) {
        if (rise < 0) return false;
        rise += seconds;
        // Motion.Launcher(opening): scale and rise on SwiftEase (9.5) or a snappy spring over 340 ms, opacity over 135 ms.
        double t = std::min(1.0, rise / .34);
        float k = float(style::Glass95() ? SwiftPosition(t) : SpringPosition(t, .86));
        float shown = .12f + .88f * float(SpringPosition(std::min(1.0, rise / .135), 1));
        Motion(shown, .965f + .035f * k, .5f, 1, 12 * (1 - k));
        // The rows are drawn into the content: draw it again while they arrive (the last of nine ends 524 ms in).
        if (style::Glass95() && seconds > 0) Render();
        if (rise < (style::Glass95() ? .53 : .34)) return true;
        rise = -1;
        Motion(1, 1, .5f, .5f, 0);
        Render();
        return false;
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
        Motion(arrive, .975f + .025f * arrive, .5f, .5f, 0);
        return appear < 1;
    }
    return false;
}

void LauncherPanel::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        bool moving = StepMotion(seconds);
        moving = StepArrival(seconds) || moving;
        moving = StepLights(seconds) || moving;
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
            Motion(1, 1, .5f, .5f, 0);
            surface.SetPlateOpacity(1);
            surface.SetBackdropOpacity(1);
            if (hooked == this) hooked = nullptr;
        }
        return moving;
    });
}

void LauncherPanel::Render() {
    spots.clear();
    if (!elements.empty()) lastElements = std::move(elements);
    elements.clear();
    surface.Draw([&](ID2D1DeviceContext* context) {
        if (wave < 1) Revealed(context);
        else Content(context);
        DrawOrb(context);
    });
}

void LauncherPanel::Revealed(ID2D1DeviceContext* context) {
    // The content comes up out of the black as the membrane arrives.
    float shown = std::clamp(wave * 1.4f, 0.f, 1.f);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), shown), nullptr);
    Content(context);
    context->PopLayer();
}

bool LauncherPanel::StepArrival(double seconds) {
    if (!budded || closing) {
        arriving = -1;
        return false;
    }
    // Not begun: it waits for the unfold's front.
    if (arriving == -1) return false;
    bool rows = arriving >= 0, ring = !Splits() && orbMorph < kMorphSeconds;
    if (rows) {
        arriving += seconds;
        if (arriving >= kArrivalSeconds) arriving = -2;
    }
    if (ring) {
        orbSpun += seconds;
        if (orbMorph >= 0) orbMorph += seconds;
        // It turns at least a moment, and as long as there is something to wait for (8 s at most).
        else if (orbSpun >= .26 && (!FluidLoading() || orbSpun > 8)) orbMorph = 0;
    }
    if (rows || ring) Render();
    return arriving >= 0 || (!Splits() && orbMorph < kMorphSeconds);
}

void LauncherPanel::RestartOrb() {
    if (!budded || closing || !surface.Visible()) return;
    // A ring that is still waiting stays where it is.
    if (orbMorph < 0) return;
    orbSpun = 0;
    orbMorph = -1;
    orbAt = D2D1::Point2F(width / 2, 34);
    Animate();
}

void LauncherPanel::DrawOrb(ID2D1DeviceContext* context) {
    if (!style::Fluid() || !budded || closing || arriving == -1) return;
    if (Splits()) {
        // It only waits until the first element grows out of it.
        if (arriving >= 0 && arriving < kSplitStart) fluid_look::Orb(context, orbAt, 11, .55f + float(arriving) * 2.2f);
        return;
    }
    D2D1_RECT_F box{};
    float corner = 0;
    bool own = OrbTarget(box, corner) && box.right > box.left && box.bottom > box.top;
    if (!own) {
        box = D2D1::RectF(1, 1, width - 1, height - 1);
        corner = radius - 1;
    }
    // Where the unfold's own ring was, going on from its turn.
    D2D1_POINT_2F centre = orbAt;
    constexpr float ring = 11;
    float turn = .55f + float(orbSpun) * 2.2f;
    if (orbMorph < 0) {
        if (own) fluid_look::Hollow(context, D2D1::RectF(box.left - 3, box.top - 3, box.right + 3, box.bottom + 3), corner + 3);
        fluid_look::Orb(context, centre, ring, turn);
        return;
    }
    float time = float(std::min(1.0, orbMorph / kMorphSeconds));
    if (time < 1)
        fluid_look::Morph(context, centre, ring, box, corner, float(SpringPosition(time, .86)), time, turn, own, own ? 1.f : 1 - time * time);
    else if (own)
        fluid_look::Rim(context, box, corner, 1.6f, turn);
}

void LauncherPanel::RevealRow(ID2D1DeviceContext* context, int index, const std::function<void()>& body) {
    if (budded && !closing && arriving != -2) {
        // The Fluid UI: the words come in from the left, a row after a row.
        float head = arriving < 0 ? 0.f : float(std::clamp((arriving - .05 * std::min(index, 8)) / .3, 0.0, 1.0));
        fluid_look::Reveal(context, D2D1::RectF(0, 0, width, height), head, body);
        return;
    }
    if (rise < 0 || !style::Glass95()) {
        body();
        return;
    }
    float k = float(SwiftPosition((rise - .07 - .028 * std::min(index, 8)) / .23));
    D2D1_MATRIX_3X2_F outer;
    context->GetTransform(&outer);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0, 9 * (1 - k)) * outer);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), k), nullptr);
    body();
    context->PopLayer();
    context->SetTransform(outer);
}

void LauncherPanel::Element(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, float corner, const std::function<void()>& body) {
    if (!style::Fluid()) {
        body();
        return;
    }
    elements[order] = rect;
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    corner = std::min(corner, std::min(w, h) / 2);
    float turn = order * .11f;
    double seconds = !Splits() ? 100 : Arrived();
    double p = seconds >= 100 ? 1 : std::clamp((seconds - kSplitStart - order * kSplitStep) / kSplitSeconds, 0.0, 1.0);
    if (p >= 1) {
        body();
        fluid_look::Rim(context, rect, corner, 1.1f, turn, .62f);
        return;
    }
    if (seconds < 0 || p <= 0) return;

    // Where it comes from: the nearest element before it, or the ring.
    D2D1_POINT_2F to = D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    D2D1_RECT_F parent = D2D1::RectF(orbAt.x - 11, orbAt.y - 11, orbAt.x + 11, orbAt.y + 11);
    bool fromRing = true;
    float nearest = 1e12f;
    for (const auto& [other, box] : lastElements) {
        if (other >= order) break;
        float dx = (box.left + box.right) / 2 - to.x, dy = (box.top + box.bottom) / 2 - to.y;
        // Not the card an element sits inside: it buds off a neighbour or an earlier piece.
        if (box.left <= rect.left && box.right >= rect.right && box.top <= rect.top && box.bottom >= rect.bottom) continue;
        if (dx * dx + dy * dy < nearest) {
            nearest = dx * dx + dy * dy;
            parent = box;
            fromRing = false;
        }
    }
    // First a bead swells on the parent's side that faces its place, then it draws away as an empty pill, and last a
    // light runs along it from the left and leaves the content behind.
    float pw = parent.right - parent.left, ph = parent.bottom - parent.top;
    D2D1_POINT_2F from = D2D1::Point2F((parent.left + parent.right) / 2, (parent.top + parent.bottom) / 2);
    float dx = to.x - from.x, dy = to.y - from.y;
    float reach = std::min(1.f, std::min(std::fabs(dx) > .1f ? pw / 2 / std::fabs(dx) : 1e6f, std::fabs(dy) > .1f ? ph / 2 / std::fabs(dy) : 1e6f));
    float bead = fromRing ? 11.f : std::min(7.f, std::min({w, h, pw, ph}) * .24f);
    float drop = fromRing ? bead : bead * float(Smooth(0, .16, p));
    D2D1_POINT_2F start = fromRing ? from : D2D1::Point2F(from.x + dx * reach, from.y + dy * reach);
    float k = float(SpringPosition(std::clamp((p - .1) / .54, 0.0, 1.0), .8));
    auto mix = [k](float a, float b) { return a + (b - a) * k; };
    D2D1_RECT_F shape = D2D1::RectF(mix(start.x - drop, rect.left), mix(start.y - drop, rect.top), mix(start.x + drop, rect.right), mix(start.y + drop, rect.bottom));
    if (shape.right - shape.left < 2 || shape.bottom - shape.top < 2) return;
    float r = std::min(mix(drop, corner), std::min(shape.right - shape.left, shape.bottom - shape.top) / 2);

    // The thread still holding it to the parent, thinning as they part.
    if (!fromRing) {
        float gapAcross = std::max(shape.left - parent.right, parent.left - shape.right);
        float gapDown = std::max(shape.top - parent.bottom, parent.top - shape.bottom);
        bool across = gapAcross > gapDown;
        float gap = across ? gapAcross : gapDown;
        float side = across ? std::min(ph, shape.bottom - shape.top) : std::min(pw, shape.right - shape.left);
        float held = (1 - float(Smooth(.26, .5, p))) * (1 - std::clamp(gap / 28.f, 0.f, 1.f));
        if (gap > -4) fluid_look::Thread(context, parent, shape, across, std::min(side * .62f, 30.f) * held, 1);
    }
    fluid_look::Ghost(context, shape, r, 1 - float(Smooth(.7, 1, p)));
    float head = float(Smooth(.52, 1, p));
    if (head > 0) {
        fluid_look::Reveal(context, rect, head, body);
        fluid_look::Sweep(context, shape, r, head);
    }
    fluid_look::Rim(context, shape, r, 1.2f, turn + float(1 - p) * .6f, 1 - .38f * float(Smooth(.7, 1, p)));
}

void LauncherPanel::Bare(ID2D1DeviceContext* context, float order, const D2D1_RECT_F& rect, const std::function<void()>& body) {
    if (!style::Fluid()) {
        body();
        return;
    }
    double seconds = !Splits() ? 100 : Arrived();
    double p = seconds >= 100 ? 1 : std::clamp((seconds - kSplitStart - order * kSplitStep) / kSplitSeconds, 0.0, 1.0);
    if (p >= 1) body();
    else if (float head = float(Smooth(.52, 1, p)); seconds >= 0 && head > 0) fluid_look::Reveal(context, rect, head, body);
}

void LauncherPanel::Press(ID2D1DeviceContext* context, int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
    if (inert) {
        body();
        return;
    }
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

void LauncherPanel::ClipSpots(size_t from, const D2D1_RECT_F& view) {
    for (size_t i = from; i < spots.size(); ++i) {
        D2D1_RECT_F& r = spots[i].rect;
        r = D2D1::RectF(std::max(r.left, view.left), std::max(r.top, view.top), std::min(r.right, view.right), std::min(r.bottom, view.bottom));
    }
}

int LauncherPanel::HitTest(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

bool LauncherPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface.Scale();
    if ((message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) && !closing &&
        Pointer(message, GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s - originY))
        return true;
    switch (message) {
    case WM_TIMER:
        if (w != kReadTimer) return Extra(message, w, l, result);  // the panel's own timers
        // The backdrop may have changed under an open Fluid panel.
        if (!closing && fade < 0 && appear >= 1 && Read(false)) DrawGlass(D2D1::RectF(0, 0, width, height));
        return true;
    case WM_MOUSEMOVE: {
        if (closing) return true;
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s - originY);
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
        down = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s - originY);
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
        int was = down, at = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s - originY);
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
    case WM_RBUTTONUP: {
        int at = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s - originY);
        if (at != kNone && !closing) Context(at);
        if (Extra(message, w, l, result)) return true;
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
        if (LOWORD(w) == WA_INACTIVE && Visible() && !keepOnDeactivate && !keepOnce) {
            POINT cursor;
            GetCursorPos(&cursor);
            RECT box;
            GetWindowRect(surface.Handle(), &box);
            if (!PtInRect(&box, cursor) && !(ownedArea && ownedArea(cursor)) && !(barArea && barArea(cursor))) Close();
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
        bool owned = (hooked->ownedArea && hooked->ownedArea(data->pt)) || glass_menu::Contains(data->pt) || (barArea && barArea(data->pt));
        if (!inside && !owned) PostMessageW(hooked->surface.Handle(), kCloseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
