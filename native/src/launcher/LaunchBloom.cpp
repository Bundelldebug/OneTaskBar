#include "launcher/LaunchBloom.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "dock/Dock.h"
#include "gfx/FrameClock.h"
#include "settings/PrefSpecs.h"
#include "shell/Icons.h"
#include "shell/Pins.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"

namespace otb {
namespace {

constexpr float kCorner = 24;
// A window that never takes the foreground (a tray app, one already running elsewhere) is not waited for longer.
constexpr double kPatience = 6, kLeast = .6;
// The settling sheet's own timeline, and where on it the fading off begins.
constexpr double kSettle = .46, kFadeFrom = .2;

RECT Frame(HWND window) {
    RECT box{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &box, sizeof(box)))) GetWindowRect(window, &box);
    return box;
}

// Where the window will be: a restored one has its place kept; a new one is guessed in the middle of the work area.
RECT Expected(const RECT& icon, HWND minimized) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST), &info);
    RECT work = info.rcWork;
    LONG width = work.right - work.left, height = work.bottom - work.top;
    RECT guess{work.left + width * 22 / 100, work.top + height * 16 / 100, work.right - width * 22 / 100, work.bottom - height * 16 / 100};
    // One that is only behind others stays where it is.
    if (minimized && !IsIconic(minimized)) {
        MONITORINFO there{sizeof(there)};
        GetMonitorInfoW(MonitorFromWindow(minimized, MONITOR_DEFAULTTONEAREST), &there);
        RECT box = Frame(minimized), inside{};
        return IntersectRect(&inside, &box, &there.rcMonitor) ? inside : guess;
    }
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (!minimized || !GetWindowPlacement(minimized, &placement)) return guess;
    MONITORINFO there{sizeof(there)};
    GetMonitorInfoW(MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &there);
    if (placement.flags & WPF_RESTORETOMAXIMIZED) return there.rcWork;
    RECT box = placement.rcNormalPosition, inside{};
    // The placement is in work area coordinates.
    OffsetRect(&box, there.rcWork.left - there.rcMonitor.left, there.rcWork.top - there.rcMonitor.top);
    return IntersectRect(&inside, &box, &there.rcMonitor) ? inside : guess;
}

}  // namespace

LaunchBloom::~LaunchBloom() { Stop(); }

bool LaunchBloom::Open(const Pin& app, const RECT& from, HWND minimized, std::function<void()> restore) {
    // One still waiting to bring its window back does so now.
    if (bringBack) bringBack();
    bringBack = nullptr;
    Stop();
    if (!style::FluidMotion() || !style::Animations()) return false;
    const Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (!prefs::kLaunchBloom.Read(settings)) return false;
    bringBack = std::move(restore);
    pin = app;
    icon = from;
    restoring = minimized;
    expected = nullptr;
    before = GetForegroundWindow();
    target = Expected(icon, minimized);
    phase = Phase::Rise;
    at = whole = looked = 0;
    if (!unfold) unfold = std::make_unique<FluidUnfold>();
    unfold->Backdrop(prefs::kLaunchBloomBlur.Read(settings));
    unfold->light = [this](ID2D1DeviceContext* context, const D2D1_RECT_F& box, float) { Paint(context, box); };
    Bud bud;
    bud.source = icon;
    // The ring is drawn here, under the picture; the unfold's own is put away.
    unfold->ringTaken = true;
    unfold->ringAmount = 0;
    unfold->ringHome = false;
    // the target monitor's own scale (the system's was wrong on a second screen at another zoom).
    UINT monitorDpi = 96, unusedDpi = 96;
    HMONITOR screen = MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST);
    float scale = SUCCEEDED(GetDpiForMonitor(screen, MDT_EFFECTIVE_DPI, &monitorDpi, &unusedDpi)) ? std::max(1.f, monitorDpi / 96.f)
                                                                                                    : std::max(1.f, float(GetDpiForSystem()) / 96.f);
    unfold->waitAt = D2D1::Point2F((target.right - target.left) / scale / 2, (target.bottom - target.top) / scale / 2);
    unfold->Fade(1);
    unfold->Begin(target, kCorner, &bud, 0);
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    return true;
}

void LaunchBloom::Stop() {
    if (!unfold) return;
    FrameClock::Instance().Stop(this);
    unfold->Hide();
}

HWND LaunchBloom::Arrived() const {
    if (restoring) return IsWindow(restoring) && !IsIconic(restoring) ? restoring : nullptr;
    HWND window = expected ? expected : GetForegroundWindow();
    if (!window || (!expected && window == before) || !IsWindowVisible(window) || IsIconic(window)) return nullptr;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!expected && process == GetCurrentProcessId()) return nullptr;
    wchar_t kind[64] = {};
    GetClassNameW(window, kind, 64);
    for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd"})
        if (wcscmp(kind, shell) == 0) return nullptr;
    int cloaked = 0;
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    RECT box = Frame(window);
    return !cloaked && box.right - box.left > 200 && box.bottom - box.top > 150 ? window : nullptr;
}

void LaunchBloom::Settle(HWND window) {
    phase = Phase::Settle;
    at = 0;
    if (!window) return;
    RECT box = Frame(window), inside{};
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    if (!IntersectRect(&inside, &box, &info.rcMonitor)) return;
    // The sheet changes shape from where it is into the window's.
    Bud bud;
    bud.source = target;
    bud.sheet = true;
    target = inside;
    unfold->Begin(target, kCorner / 2, &bud, 0);
}

bool LaunchBloom::Step(double seconds) {
    whole += seconds;
    // The way up is a little slower than a panel's, so the drop leaving the icon is seen.
    at += (phase == Phase::Rise ? seconds * .75 : seconds) * style::Pace();
    if (bringBack && whole >= .3) {
        // The frame clock runs a copy of this step: the call is taken out first.
        auto restore = std::move(bringBack);
        bringBack = nullptr;
        restore();
    }
    if (phase != Phase::Settle && whole - looked >= .08) {
        looked = whole;
        HWND window = whole >= kLeast ? Arrived() : nullptr;
        if (window || whole >= kPatience) {
            Log("launch-bloom", window ? "window after " + std::to_string(int(whole * 1000)) + " ms" : "no window came");
            Settle(window);
        }
    }
    if (phase == Phase::Settle) {
        if (at >= kSettle) {
            unfold->Hide();
            return false;
        }
        double gone = std::clamp((at - kFadeFrom) / (kSettle - kFadeFrom), 0.0, 1.0);
        unfold->Fade(float(1 - gone * gone * (3 - 2 * gone)));
        unfold->Frame(at);
        return true;
    }
    if (phase == Phase::Rise && at >= FluidUnfold::kTotal) phase = Phase::Wait;
    unfold->Frame(std::min(at, double(FluidUnfold::kTotal)));
    return true;
}

void LaunchBloom::Paint(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    float width = box.right - box.left, height = box.bottom - box.top;
    float dpi = 96, unused = 96;
    context->GetDpi(&dpi, &unused);
    // the picture starts as big as the dock's own icon (it used to start at 42 % of the drop: the icon
    // shrank at once and then grew, a jump) and grows to 64 as the drop opens.
    float start = std::max(8.f, float(icon.right - icon.left) * 96.f / dpi);
    float side = std::min(width, height), open = std::clamp((side - start) / std::max(1.f, 150 - start), 0.f, 1.f);
    float size = std::min(side, start + (64 - start) * open * open * (3 - 2 * open));
    if (size < 6) return;
    D2D1_POINT_2F centre = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    float alpha = phase == Phase::Settle ? float(std::clamp(1 - at / kFadeFrom, 0.0, 1.0)) : 1.f;
    D2D1_RECT_F picture = D2D1::RectF(centre.x - size / 2, centre.y - size / 2, centre.x + size / 2, centre.y + size / 2);
    if (auto* bitmap = Icons::Get(context, DockIconSource(pin), int(64 * dpi / 96 + .5f), DockIconIdentity(pin)))
        context->DrawBitmap(bitmap, picture, alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    float ring = std::clamp(float((whole - .3) / .2), 0.f, 1.f) * alpha;
    if (ring > 0 && height > size + 90) fluid_look::Orb(context, D2D1::Point2F(centre.x, centre.y + size / 2 + 34), 11, float(whole) * 2.6f, ring);
}

}  // namespace otb
