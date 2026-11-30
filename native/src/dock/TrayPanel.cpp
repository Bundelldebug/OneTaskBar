#include "dock/TrayPanel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Readability.h"

namespace otb {

namespace {

constexpr UINT kSessionMessage = WM_APP + 71, kOutsideMessage = WM_APP + 72;
constexpr UINT_PTR kRefreshTimer = 1, kHideTimer = 2;
constexpr float kRadius = 28;
TrayPanel* hooked = nullptr;
HWND hookedWindow = nullptr;

// TrayPanelSizing.
float Size() {
    Json settings;
    int percent = 100;
    if (data::Load(L"settings.json", settings)) percent = int(settings["TrayPanelPercent"].Number(100));
    return float(std::clamp(percent, 50, 130)) / 100;
}

}  // namespace

TrayPanel::TrayPanel() : surface(L"One TaskBar · 시스템 트레이", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

TrayPanel::~TrayPanel() {
    End();
}

void TrayPanel::Toggle(const RECT& chevron, bool below) {
    if (opening || (surface.Visible() && !leaving)) {
        Dismiss();
        return;
    }
    End();
    anchor = chevron;
    under = below;
    opening = true;
    session.reset(new TraySession(surface.Handle(), kSessionMessage, ++generation));
    session->Open();
}

void TrayPanel::Present() {
    items = session->Items();
    if (items.empty()) return;
    bitmaps.clear();
    presses.clear();
    hover = down = -1;
    zoom = Size();
    int count = int(items.size());
    columns = std::clamp(int(std::ceil(std::sqrt(double(count)))), 1, 5);
    int rows = (count + columns - 1) / columns;
    width = columns * 48 * zoom + 26 * zoom;
    height = rows * 48 * zoom + 26 * zoom;
    float scale = surface.Scale();
    int pw = int(std::lround(width * scale)), ph = int(std::lround(height * scale)), gap = int(std::lround(8 * scale));
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    // TrayPlacement.Target: centred on the chevron, 8 beyond it, 8 inside the monitor.
    int x = (anchor.left + anchor.right) / 2 - pw / 2, y = under ? anchor.bottom + gap : anchor.top - ph - gap;
    x = std::clamp<int>(x, info.rcMonitor.left + gap, std::max<int>(info.rcMonitor.left + gap, info.rcMonitor.right - pw - gap));
    y = std::clamp<int>(y, info.rcMonitor.top + gap, std::max<int>(info.rcMonitor.top + gap, info.rcMonitor.bottom - ph - gap));
    surface.Place(x, y, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    int legibility = readability::At(surface.Handle(), surface.Scale());
    arrival.Begin([this, shape, legibility] {
        arrival.Glass(surface, shape, kRadius, legibility);
        Render();
    });
    arrival.Glass(surface, shape, kRadius, legibility);
    leaving = false;
    shown = Tween{};
    shown.value = shown.from = shown.to = 0;
    Render();
    Animate(1, false);
    surface.Show();
    SetTimer(surface.Handle(), kRefreshTimer, 250, nullptr);
    hooked = this;
    hookedWindow = surface.Handle();
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, OutsideHook, GetModuleHandleW(nullptr), 0);
    Log("tray", "icons " + std::to_string(count));
}

// Motion.Launcher: it grows from .965 about its bottom, 12 up, and fades in; out it shrinks and fades.
void TrayPanel::Animate(float to, bool out) {
    leaving = out;
    shown.Start(to, out ? .145 : .34, 1);
    auto apply = [this] {
        float t = std::clamp(shown.value, 0.f, 1.f), shift = (under ? -1 : 1) * 12 * (1 - t);
        surface.SetContentMotion(t, .965f + .035f * t, .5f, under ? 0.f : 1.f, shift);
        surface.SetPlateOpacity(t);
        surface.SetBackdropOpacity(t);
    };
    apply();
    FrameClock::Instance().Run(this, [this, apply](double seconds) {
        shown.Step(seconds);
        apply();
        if (!shown.Moving() && leaving) {
            // The window goes once the clock is done with it.
            SetTimer(surface.Handle(), kHideTimer, 1, nullptr);
        }
        return shown.Moving();
    });
    if (out && !shown.Moving()) SetTimer(surface.Handle(), kHideTimer, 1, nullptr);
}

void TrayPanel::Dismiss() {
    if (opening) {
        End();
        return;
    }
    if (!surface.Visible() || leaving) return;
    KillTimer(surface.Handle(), kRefreshTimer);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Tip(-1);
    Animate(0, true);
}

void TrayPanel::Close() {
    End();
}

void TrayPanel::End() {
    opening = leaving = false;
    KillTimer(surface.Handle(), kRefreshTimer);
    KillTimer(surface.Handle(), kHideTimer);
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&presses);
    arrival.Stop();
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Tip(-1);
    if (surface.Visible()) surface.Hide();
    session.reset();
}

void TrayPanel::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, D2D1::RectF(0, 0, width, height), kRadius, [&] {
        context->Clear(D2D1::ColorF(0, 0, 0, 0));
        if (bitmaps.size() != items.size()) bitmaps.assign(items.size(), Com<ID2D1Bitmap>());
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Wash(.09f), brush.Put());
        float cell = 48 * zoom, margin = 12 * zoom, icon = 26 * zoom;
        for (int i = 0; i < int(items.size()); ++i) {
            float x = margin + (i % columns) * cell, y = margin + (i / columns) * cell;
            D2D1_POINT_2F centre = D2D1::Point2F(x + cell / 2, y + cell / 2);
            D2D1_MATRIX_3X2_F before;
            context->GetTransform(&before);
            auto press = presses.find(i);
            float scale = press != presses.end() ? press->second.scale.value : 1;
            float opacity = press != presses.end() ? press->second.opacity.value : 1;
            context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, centre) * before);
            if (i == hover) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 2, y + 2, x + cell - 2, y + cell - 2), 18 * zoom, 18 * zoom), brush.Get());
            const TrayIconImage& image = items[i].image;
            if (image.width && !bitmaps[i])
                context->CreateBitmap(D2D1::SizeU(image.width, image.height), image.pixels.data(), image.width * 4,
                                      D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), bitmaps[i].Put());
            if (bitmaps[i]) {
                // TrayIconVisual: fitted into the icon square, keeping its shape.
                float fit = icon / float(std::max(image.width, image.height)), w = image.width * fit, h = image.height * fit;
                context->DrawBitmap(bitmaps[i].Get(), D2D1::RectF(centre.x - w / 2, centre.y - h / 2, centre.x + w / 2, centre.y + h / 2), opacity,
                                    D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            } else {
                glyphs::Draw(context, "desktops", material::Text(opacity), centre, 23 * zoom);
            }
            context->SetTransform(before);
        }
        });
    });
}

int TrayPanel::HitTest(float x, float y) const {
    float cell = 48 * zoom, margin = 12 * zoom;
    if (x < margin || y < margin || x >= margin + columns * cell) return -1;
    int index = int((y - margin) / cell) * columns + int((x - margin) / cell);
    return index >= 0 && index < int(items.size()) ? index : -1;
}

// The button's name, as its tooltip.
void TrayPanel::Tip(int index) {
    if (!tip) {
        tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                              surface.Handle(), nullptr, GetModuleHandleW(nullptr), nullptr);
        TOOLINFOW info{TTTOOLINFOW_V1_SIZE};
        info.uFlags = TTF_TRACK | TTF_ABSOLUTE;
        info.hwnd = surface.Handle();
        info.uId = 1;
        info.lpszText = const_cast<wchar_t*>(L"");
        SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, 400);
    }
    TOOLINFOW info{TTTOOLINFOW_V1_SIZE};
    info.hwnd = surface.Handle();
    info.uId = 1;
    if (index < 0 || index >= int(items.size())) {
        SendMessageW(tip, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&info));
        return;
    }
    tipText = items[index].name;
    info.lpszText = const_cast<wchar_t*>(tipText.c_str());
    SendMessageW(tip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
    POINT at;
    GetCursorPos(&at);
    SendMessageW(tip, TTM_TRACKPOSITION, 0, MAKELPARAM(at.x, at.y + 20));
    SendMessageW(tip, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&info));
}

bool TrayPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    auto react = [this] {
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
    };
    switch (message) {
    case kSessionMessage:
        // A notice of an earlier session is of no concern.
        if (!session || l != generation) return true;
        if (w == TraySession::kOpened) {
            opening = false;
            Present();
        } else if (w == TraySession::kFailed) {
            End();
            Log("tray", "overflow not readable");
            if (failed) failed();
        } else if (w == TraySession::kUpdated) {
            items = session->Items();
            bitmaps.clear();
            if (surface.Visible()) Render();
        } else if (w == TraySession::kGone) {
            Dismiss();
        }
        return true;
    case kOutsideMessage:
        Dismiss();
        return true;
    case WM_TIMER:
        if (w == kRefreshTimer && session) {
            session->Refresh();
        } else if (w == kHideTimer) {
            End();
        }
        return true;
    case WM_MOUSEMOVE: {
        if (leaving) return true;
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
            Tip(hover);
            react();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover >= 0) {
            presses[hover].Leave();
            hover = -1;
            Tip(-1);
            react();
        }
        return true;
    case WM_LBUTTONDOWN:
        down = HitTest(x, y);
        if (down >= 0 && !leaving) {
            presses[down].Down();
            react();
        }
        return true;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        int at = HitTest(x, y);
        bool context = message == WM_RBUTTONUP;
        if (!leaving && session && at >= 0 && (context || at == down)) {
            // The panel goes at once; the session finishes the press and then closes the overflow.
            session->Invoke(size_t(at), context);
            End();
        } else if (down >= 0) {
            presses[down].Up(false);
            react();
        }
        down = -1;
        return true;
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK TrayPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hookedWindow, &window);
        // A press on the chevron closes it by Toggle.
        if (!PtInRect(&window, data->pt) && !PtInRect(&hooked->anchor, data->pt)) PostMessageW(hookedWindow, kOutsideMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
