#include "dock/TrayPanel.h"
#include "gfx/Colours.h"
#include "ui/Tip.h"
#include "ui/TouchInput.h"
#include "dock/PopupPlacement.h"
#include "ui/Style.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/RustFeatures.h"
#include "gfx/FrameClock.h"
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Readability.h"
#include "ui/TrayArtwork.h"

namespace otb {

namespace {

// The press that opened an app's menu is let go within these times (ms): that release does not close it.
constexpr ULONGLONG kMenuSettles = 80, kMenuSettlesRight = 220;
constexpr UINT kSessionMessage = WM_APP + 71, kOutsideMessage = WM_APP + 72, kResumeRefreshMessage = WM_APP + 73;
constexpr UINT_PTR kRefreshTimer = 1, kHideTimer = 2, kClickTimer = 3;
constexpr UINT kRefreshMs = 250;
constexpr float kRadius = 28;
TrayPanel* hooked = nullptr;
HWND hookedWindow = nullptr;

bool HideOverflowOnContext() {
    Json settings;
    return data::Load(L"settings.json", settings) && prefs::kTrayMenuAlone.Read(settings);
}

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

void TrayPanel::TogglePinned(const RECT& target, bool below, std::shared_ptr<PinnedTraySource> source) {
    if (opening || (surface.Visible() && !leaving)) {
        Dismiss();
        return;
    }
    End();
    anchor = target;
    under = below;
    pinned = std::move(source);
    if (!pinned)
        return;
    pinned->Subscribe(surface.Handle());
    ReadPinned(pinned->Items());
    Present();
}

void TrayPanel::ReadPinned(std::vector<PinnedTrayItem> next) {
    items.clear();
    pinnedKeys.clear();
    for (auto& item : next) {
        pinnedKeys.push_back(std::move(item.key));
        items.push_back(TrayIconItem{std::move(item.name), {}, std::move(item.image)});
    }
}

void TrayPanel::AnimateTray(bool resizing) {
    hover = down = -1;
    pendingClick = -1;
    if (!resizing) requestedZoom = Size();
    int count = int(items.size());
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    const auto grid = otb_tray_grid(count, requestedZoom,
        (info.rcMonitor.right - info.rcMonitor.left - 16) / scale,
        (info.rcMonitor.bottom - info.rcMonitor.top - 16) / scale);
    columns = grid.columns;
    zoom = grid.zoom;
    const int rows = (count + columns - 1) / columns;
    width = (columns * 48 + 26) * zoom;
    height = (rows * 48 + 26) * zoom;
    int pw = int(std::lround(width * scale)), ph = int(std::lround(height * scale)), gap = int(std::lround(8 * scale));
    // TrayPlacement.Target: centred on the chevron, 8 beyond it, 8 inside the monitor.
    RECT placed = DockBeside(anchor, pw, ph, info.rcMonitor, under ? 1 : style::dockEdge, gap);
    surface.Place(placed.left, placed.top, pw, ph);
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    int legibility = readability::At(surface.Handle(), surface.Scale());
    if (resizing) {
        arrival.Stop();
        arrival.Glass(surface, shape, kRadius, legibility);
        Render();
        return;
    }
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
    if (session)
        SetTimer(surface.Handle(), kRefreshTimer, kRefreshMs, nullptr);
    hooked = this;
    hookedWindow = surface.Handle();
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, OutsideHook, GetModuleHandleW(nullptr), 0);
    Log("tray", "icons " + std::to_string(count));
}

void TrayPanel::Present() {
    if (session)
        items = session->Items();
    if (items.empty()) return;
    bitmaps.clear();
    presses.clear();
    AnimateTray();
}

// Motion.Launcher: it grows from .965 about its bottom, 12 up, and fades in; out it shrinks and fades.
void TrayPanel::Animate(float to, bool out) {
    leaving = out;
    shown.Start(to, out ? .12 : .19, 1);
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
    contextMenuOpen = false;
    contextMenuAt = 0;
    if (opening) {
        End();
        return;
    }
    if (!surface.Visible() || leaving) return;
    KillTimer(surface.Handle(), kRefreshTimer);
    if (hooked == this) {
        hooked = nullptr;
        hookedWindow = nullptr;
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Tip(-1);
    Animate(0, true);
}

void TrayPanel::Close() {
    End();
}

void TrayPanel::End() {
    opening = leaving = tracking = contextMenuOpen = false;
    contextMenuAt = 0;
    down = hover = -1;
    KillTimer(surface.Handle(), kRefreshTimer);
    KillTimer(surface.Handle(), kHideTimer);
    KillTimer(surface.Handle(), kClickTimer);
    pendingClick = -1;
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&presses);
    arrival.Stop();
    if (hooked == this) {
        hooked = nullptr;
        hookedWindow = nullptr;
    }
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Tip(-1);
    if (surface.Visible()) surface.Hide();
    session.reset();
    if (pinned)
        pinned->Unsubscribe(surface.Handle());
    pinned.reset();
    pinnedKeys.clear();
    items.clear();
    bitmaps.clear();
    artworkDevice.Reset();
    presses.clear();
}

void TrayPanel::DrawTrayImages(ID2D1DeviceContext*& context) {
    Com<ID2D1Device> native;
    context->GetDevice(native.Put());
    auto identity = native.As<IUnknown>();
    auto ink = material::Text();
    if (identity.Get() != artworkDevice.Get() || ink.r != artworkInk.r || ink.g != artworkInk.g || ink.b != artworkInk.b) {
        artworkDevice = std::move(identity);
        artworkInk = ink;
        bitmaps.clear();
    }
    if (bitmaps.size() != items.size()) bitmaps.assign(items.size(), Com<ID2D1Bitmap>());
    Com<ID2D1SolidColorBrush> brush;
    if (hover >= 0) context->CreateSolidColorBrush(material::Wash(.09f), brush.Put());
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
        if (i == hover && brush) context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 2, y + 2, x + cell - 2, y + cell - 2), 18 * zoom, 18 * zoom), brush.Get());
        const TrayIconImage& image = items[i].image;
        if (image.width && !bitmaps[i])
            bitmaps[i] = tray_art::Bitmap(context, image, ink);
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
}

void TrayPanel::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        arrival.Content(context, D2D1::RectF(0, 0, width, height), kRadius, [&] {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        DrawTrayImages(context);
        });
    });
}

int TrayPanel::HitTest(float x, float y) const {
    return otb_tray_hit(int(items.size()), columns, zoom, x, y);
}

// The button's name, as its tooltip.
void TrayPanel::Tip(int index) {
    if (index < 0 || index >= int(items.size()) || items[size_t(index)].name.empty()) ui::HideTip(surface.Handle());
    else ui::ShowTip(surface.Handle(), items[size_t(index)].name);
}

bool TrayPanel::ReleaseSession(UINT& message, float& x, float& y, auto& react) {
    int at = HitTest(x, y);
    bool context = message == WM_RBUTTONUP;
    if (!leaving && pinned && at >= 0 && (context || at == down)) {
        pinned->Invoke(pinnedKeys[size_t(at)], context);
        if (context && HideOverflowOnContext()) {
            Tip(-1);
            contextMenuOpen = true;
            contextMenuAt = GetTickCount64();
        } else {
            End();
        }
    } else if (!leaving && session && at >= 0 && !context && at == down) {
        if (pendingClick == at) {
            KillTimer(surface.Handle(), kClickTimer);
            pendingClick = -1;
            session->Invoke(size_t(at), false, 2);
            End();
        } else {
            pendingClick = at;
            SetTimer(surface.Handle(), kClickTimer, GetDoubleClickTime(), nullptr);
            presses[down].Up(true);
            react();
        }
    } else if (!leaving && session && at >= 0 && context) {
        KillTimer(surface.Handle(), kClickTimer);
        pendingClick = -1;
        Tip(-1);
        if (HideOverflowOnContext()) {
            // Keep our tray panel visible behind the app's context menu while Windows' overflow stays masked.
            KillTimer(surface.Handle(), kRefreshTimer);
            contextMenuOpen = true;
            contextMenuAt = GetTickCount64();
            session->Invoke(size_t(at), true);
        } else {
            // Legacy path: Windows' own overflow opens for the menu, so close our panel at once.
            session->Invoke(size_t(at), true);
            End();
        }
    } else if (down >= 0) {
        presses[down].Up(false);
        react();
    }
    down = -1;
    return true;
}

void TrayPanel::UpdateTrayItems() {
    auto next = pinned->Items();
    const bool resized = next.size() != items.size();
    bool sameOrder = !resized && pinnedKeys.size() == next.size();
    for (size_t i = 0; sameOrder && i < next.size(); ++i)
        sameOrder = pinnedKeys[i] == next[i].key && items[i].name == next[i].name;
    if (sameOrder && !next.empty()) {
        // A status icon may animate while the pointer is held. Only replace its pixels.
        bool changed = false;
        for (size_t i = 0; i < next.size(); ++i) {
            if (items[i].image == next[i].image) continue;
            items[i].image = std::move(next[i].image);
            if (i < bitmaps.size()) bitmaps[i].Reset();
            changed = true;
        }
        if (changed && surface.Visible()) Render();
        return;
    }
    down = hover = -1;
    FrameClock::Instance().Stop(&presses);
    presses.clear();
    Tip(-1);
    ReadPinned(std::move(next));
    bitmaps.clear();
    if (items.empty())
        Dismiss();
    else if (!surface.Visible())
        Present();
    else if (resized)
        AnimateTray(true);
    else
        Render();
}

bool TrayPanel::TrackTrayHover(float& x, float& y, auto& react) {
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

void TrayPanel::DispatchPendingClick() {
    KillTimer(surface.Handle(), kClickTimer);
    int at = pendingClick;
    pendingClick = -1;
    if (at >= 0 && session && !leaving) {
        session->Invoke(size_t(at), false);
        End();
    }
}

void TrayPanel::DragTrayItem() {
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

std::optional<bool> TrayPanel::HandleTrayUpdate(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case PinnedTraySource::kChanged:
        if (pinned && !leaving) {
            UpdateTrayItems();
        }
        return true;
    case kSessionMessage:
        // A notice of an earlier session is of no concern.
        if (!session || lParam != generation) return true;
        if (wParam == TraySession::kOpened) {
            opening = false;
            Present();
        } else if (wParam == TraySession::kFailed) {
            End();
            Log("tray", "overflow not readable");
            if (failed) failed();
        } else if (wParam == TraySession::kUpdated) {
            items = session->Items();
            bitmaps.clear();
            if (surface.Visible()) Render();
        } else if (wParam == TraySession::kGone) {
            if (!contextMenuOpen) Dismiss();
        }
        return true;
    case kOutsideMessage:
        Dismiss();
        return true;
    case kResumeRefreshMessage:
        if (contextMenuOpen) {
            contextMenuOpen = false;
            contextMenuAt = 0;
            if (session && surface.Visible() && !leaving) {
                SetTimer(surface.Handle(), kRefreshTimer, kRefreshMs, nullptr);
                session->Refresh();
            }
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> TrayPanel::HandleTrayPointer(UINT& message, WPARAM& wParam, float& x, float& y, auto& react) {
    switch (message) {
    case WM_TIMER:
        if (wParam == kRefreshTimer && session) {
            session->Refresh();
        } else if (wParam == kHideTimer) {
            End();
        } else if (wParam == kClickTimer) {
            DispatchPendingClick();
        }
        return true;
    case WM_MOUSEMOVE: {
        return TrackTrayHover(x, y, react);
    }
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
    case WM_MOUSELEAVE:
        if (down >= 0) {
            presses[down].Up(false);
            down = -1;
            react();
        }
        if (message != WM_MOUSELEAVE) return false;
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
    }
    return std::nullopt;
}

bool TrayPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    auto react = [this] {
        DragTrayItem();
    };
    if (auto handled = HandleTrayUpdate(message, w, l)) return *handled;
    if (auto handled = HandleTrayPointer(message, w, x, y, react)) return *handled;
    switch (message) {
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        return ReleaseSession(message, x, y, react);
    }
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK TrayPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        if (hooked->contextMenuOpen) {
            const ULONGLONG elapsed = GetTickCount64() - hooked->contextMenuAt;
            const bool dismissUp =
                ((w == WM_LBUTTONUP || w == WM_MBUTTONUP || w == WM_XBUTTONUP) && elapsed >= kMenuSettles) ||
                (w == WM_RBUTTONUP && elapsed >= kMenuSettlesRight);
            if (dismissUp && !PtInRect(&hooked->anchor, data->pt)) {
                HWND target = WindowFromPoint(data->pt);
                HWND root = target ? GetAncestor(target, GA_ROOT) : nullptr;
                if (target != hookedWindow && root != hookedWindow)
                    PostMessageW(hookedWindow, kOutsideMessage, 0, 0);
                else
                    PostMessageW(hookedWindow, kResumeRefreshMessage, 0, 0);
            }
        } else if (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN) {
            RECT window;
            GetWindowRect(hookedWindow, &window);
            // A press on the chevron closes it by Toggle.
            if (!PtInRect(&window, data->pt) && !PtInRect(&hooked->anchor, data->pt))
                PostMessageW(hookedWindow, kOutsideMessage, 0, 0);
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
