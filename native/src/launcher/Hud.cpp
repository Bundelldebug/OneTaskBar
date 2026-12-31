#include "launcher/Hud.h"

#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/StartKey.h"
#include "ui/Material.h"
#include "ui/OutputKind.h"
#include "ui/PillSlider.h"
#include "ui/Readability.h"
#include "ui/Style.h"

namespace otb {

namespace {
constexpr UINT_PTR kHideTimer = 1;
constexpr float kWidth = 286;
// GUID_VIDEO_CURRENT_MONITOR_BRIGHTNESS.
constexpr GUID kPanelBrightness{0x8ffee2c6, 0x2d01, 0x46be, {0xad, 0xb9, 0x39, 0x8a, 0xdd, 0xc5, 0xb4, 0xff}};
}  // namespace

Hud::Hud() : surface(L"One TaskBar · 밝기 및 음량", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    audio.reset(new AudioWatcher(surface.Handle()));
    if (!audio->Read(volume, silent)) volume = -1;
    light.reset(new Brightness(surface.Handle()));
    brightnessNotify = RegisterPowerSettingNotification(surface.Handle(), &kPanelBrightness, DEVICE_NOTIFY_WINDOW_HANDLE);
}

Hud::~Hud() {
    FrameClock::Instance().Stop(this);
    if (brightnessNotify) UnregisterPowerSettingNotification(brightnessNotify);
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

void Hud::Reported(int value) {
    if (reported < 0) Log("hud", "panel brightness " + std::to_string(value));
    bool changed = reported >= 0 && value != reported;
    reported = value;
    if (!changed) return;
    reportedAt = GetTickCount64();
    // Only a change a key asked for: Windows has just brought up its bar, or ours is still up showing brightness (a held
    // key does not bring Windows' bar up again). The adaptive brightness changes the level without either.
    bool showing = (surface.Visible() && !showingVolume) || (islandLightAt && reportedAt - islandLightAt < 1600), wanted = asked && reportedAt - asked < 1200;
    if ((showing || wanted) && !(busy && busy())) {
        brightnessAsked = false;
        Show(true, value, false);
    }
}

bool Hud::Replace() {
    int value = 0;
    bool muted = false;
    bool read = audio->Read(value, muted);
    if (read && volume >= 0 && (value != volume || muted != silent)) {
        Observe(value, muted);
        return true;
    }
    // A volume key that changed nothing (already at an end) or whose change was shown before Windows' bar came up.
    ULONGLONG key = StartKey::VolumeKeyAt();
    if (read && key && GetTickCount64() - key < 700) {
        if (!(busy && busy()) && !(island && island())) Show(false, value, muted);
        return true;
    }
    if (surface.Visible() && showingVolume && GetTickCount64() - shownVolumeAt < 350) return true;
    // A brightness key: show the level Windows has just reported, or wait for it. Without a level to read, Windows' bar
    // stays.
    asked = GetTickCount64();
    if (reportedAt && asked - reportedAt < 500) {
        if (!(busy && busy())) Show(true, reported, false);
        return true;
    }
    if (light->Last() < 0 && reported < 0) {
        light->Refresh();
        return false;
    }
    brightnessAsked = true;
    light->Refresh();
    return true;
}

bool Hud::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    switch (message) {
    case WM_POWERBROADCAST: {
        auto* setting = reinterpret_cast<POWERBROADCAST_SETTING*>(l);
        if (w != PBT_POWERSETTINGCHANGE || !setting || !IsEqualGUID(setting->PowerSetting, kPanelBrightness) || setting->DataLength < sizeof(DWORD)) return false;
        Reported(int(*reinterpret_cast<const DWORD*>(setting->Data)));
        result = TRUE;
        return true;
    }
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
    float height = style::Version() >= 90 ? 60.f : 62.f, radius = height / 2;
    D2D1_RECT_F box = D2D1::RectF(0, 0, kWidth, height);
    // A new level changes the content only; the glass is drawn when the bar comes up and while it grows.
    if (style::Fluid()) {
        if (plateDue || arrival.Running()) arrival.Glass(surface, box, radius, legibility);
    } else if (plateDue) {
        surface.SetGlassShape(box, radius);
        // Modern bars before 9.5 have no border; the 9.5 one has the single outer edge.
        surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, box, radius, style::Glass95() || style::Version() < 90, legibility); });
    }
    plateDue = false;
    const char* glyph = "brightness";
    if (!brightness) {
        const char* device = muted || value <= 0 ? nullptr : OutputKind(audio->DeviceName());
        glyph = device ? device : muted || value <= 0 ? "mute" : value <= 33 ? "volume-low" : "volume";
    }
    int shown = muted ? 0 : value;
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, box, radius, [&] {
        // From 9.0 the slider is the whole bar; before it is inset in the panel, on the dark track.
        std::wstring output = !brightness ? audio->DeviceName() : std::wstring();
        if (style::Version() >= 90) DrawGlassSlider(context, box, shown, glyph, false, false, output);
        else DrawClassicSlider(context, D2D1::RectF(10, 9, kWidth - 10, height - 9), shown, glyph, output);
        });
    });
}

void Hud::PlaceHudOnScreen(bool& brightness, int& value, bool& muted, bool& visible) {
    // Settings and the screen behind are read when the bar comes up, not for each step of a held key: both hold up the
    // thread that also serves the keyboard hook.
    if (!visible) style::Reload();
    POINT pointer{};
    GetCursorPos(&pointer);
    MONITORINFO monitor{sizeof(monitor)};
    HMONITOR targetMonitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY);
    GetMonitorInfoW(targetMonitor, &monitor);
    const RECT& screen = monitor.rcMonitor;
    surface.UseMonitorDpi(targetMonitor);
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
    if (!visible) {
        legibility = readability::At(surface.Handle(), s);
        plateDue = true;
        arrival.Begin([this] { Render(lastBrightness, lastValue, lastMuted); });
    }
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

void Hud::Show(bool brightness, int value, bool muted) {
    if (brightness && islandLight && islandLight(value)) {
        islandLightAt = GetTickCount64();
        return;
    }
    bool visible = surface.Visible();
    PlaceHudOnScreen(brightness, value, muted, visible);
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
