#include "launcher/Hud.h"

#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Material.h"
#include "ui/OutputKind.h"
#include "ui/PillSlider.h"
#include "ui/Readability.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr UINT_PTR kHideTimer = 1;
constexpr float kWidth = 286;
}  // namespace

Hud::Hud() : surface(L"One TaskBar · 밝기 및 음량", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    audio.reset(new AudioWatcher(surface.Handle()));
    if (!audio->Read(volume, silent)) volume = -1;
    light.reset(new Brightness(surface.Handle()));
}

Hud::~Hud() {
    FrameClock::Instance().Stop(this);
    audio.reset();
    light.reset();
}

void Hud::Observe(int value, bool muted) {
    bool changed = volume >= 0 && (value != volume || muted != silent);
    volume = value;
    silent = muted;
    // Switching the output (earbuds connecting) brings that device's own level: not the owner's doing.
    if (!changed || (switchedAt && GetTickCount64() - switchedAt < 2500)) return;
    if ((busy && busy()) || (island && island())) return;
    Show(false, value, muted);
}

bool Hud::Replace() {
    int value = 0;
    bool muted = false;
    if (audio->Read(value, muted) && volume >= 0 && (value != volume || muted != silent)) {
        Observe(value, muted);
        return true;
    }
    if (surface.Visible() && showingVolume && GetTickCount64() - shownVolumeAt < 350) return true;
    // A brightness key: read the new level and show it. Without a level to read, Windows' bar stays.
    if (light->Last() < 0) {
        light->Refresh();
        return false;
    }
    brightnessAsked = true;
    light->Refresh();
    return true;
}

bool Hud::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    switch (message) {
    case AudioWatcher::kVolumeMessage:
        Observe(int(w), l != 0);
        return true;
    case AudioWatcher::kDeviceMessage:
        switchedAt = GetTickCount64();
        audio->Rebind();
        return true;
    case Brightness::kBrightnessMessage:
        if (brightnessAsked && int(w) >= 0) {
            brightnessAsked = false;
            if (!(busy && busy())) Show(true, int(w), false);
        }
        return true;
    case WM_TIMER:
        if (w != kHideTimer) return false;
        KillTimer(surface.Handle(), kHideTimer);
        Dismiss();
        return true;
    case WM_NCHITTEST:
        result = HTTRANSPARENT;
        return true;
    default:
        return false;
    }
}

void Hud::Opacity(float value) {
    surface.SetContentMotion(value, 1, .5f, .5f, 0);
    surface.SetPlateOpacity(value);
    surface.SetBackdropOpacity(value);
}

void Hud::Render(bool brightness, int value, bool muted) {
    float s = surface.Scale(), height = style::Version() >= 90 ? 60.f : 62.f, radius = height / 2;
    D2D1_RECT_F box = D2D1::RectF(0, 0, kWidth, height);
    int legibility = readability::At(surface.Handle(), s);
    if (style::Fluid()) {
        arrival.Glass(surface, box, radius, legibility);
    } else {
        surface.SetGlassShape(box, radius);
        // Modern bars before 9.5 have no border; the 9.5 one has the single outer edge.
        surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, box, radius, style::Glass95() || style::Version() < 90, legibility); });
    }
    const char* glyph = "brightness";
    if (!brightness) {
        const char* device = muted || value <= 0 ? nullptr : OutputKind(audio->DeviceName());
        glyph = device ? device : muted || value <= 0 ? "mute" : value <= 33 ? "volume-low" : "volume";
    }
    int shown = muted ? 0 : value;
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, box, radius, [&] {
        // From 9.0 the slider is the whole bar; before it is inset in the panel, on the dark track.
        if (style::Version() >= 90) DrawGlassSlider(context, box, shown, glyph, false);
        else DrawClassicSlider(context, D2D1::RectF(10, 9, kWidth - 10, height - 9), shown, glyph);
        });
    });
}

void Hud::Show(bool brightness, int value, bool muted) {
    style::Reload();
    bool visible = surface.Visible();
    POINT pointer{};
    GetCursorPos(&pointer);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY), &monitor);
    const RECT& screen = monitor.rcMonitor;
    // Onto that monitor first, so the scale is its own (WM_DPICHANGED).
    RECT now{};
    GetWindowRect(surface.Handle(), &now);
    if (!visible || MonitorFromRect(&now, MONITOR_DEFAULTTONEAREST) != MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY))
        SetWindowPos(surface.Handle(), nullptr, screen.left + 20, screen.top + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    float s = surface.Scale(), height = style::Version() >= 90 ? 60.f : 62.f;
    float bottom = std::max(64.f, float(screen.bottom - monitor.rcWork.bottom) / s);
    int width = int(kWidth * s + .5f), tall = int(height * s + .5f);
    surface.Place(screen.left + (screen.right - screen.left - width) / 2, screen.bottom - int((bottom + 20) * s + .5f) - tall, width, tall);
    FrameClock::Instance().Stop(this);
    // A bar already on screen only takes the new level; the entrance is for a bar that was away.
    if (!visible) arrival.Begin([this] { Render(lastBrightness, lastValue, lastMuted); });
    lastBrightness = brightness;
    lastValue = value;
    lastMuted = muted;
    Render(brightness, value, muted);
    Opacity(1);
    surface.Show();
    SetWindowPos(surface.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    showingVolume = !brightness;
    if (!brightness) shownVolumeAt = GetTickCount64();
    SetTimer(surface.Handle(), kHideTimer, 1500, nullptr);
}

void Hud::Dismiss() {
    if (!surface.Visible()) return;
    fade = Tween{};
    fade.Start(0, .145, 1);
    if (!style::Animations()) {
        surface.Hide();
        return;
    }
    FrameClock::Instance().Run(this, [this](double seconds) {
        fade.Step(seconds);
        Opacity(fade.value);
        if (fade.Moving()) return true;
        surface.Hide();
        Opacity(1);
        return false;
    });
}

}  // namespace otb
