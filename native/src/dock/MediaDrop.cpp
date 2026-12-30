#include "dock/MediaDrop.h"
#include "dock/TopBar.h"
#include "ui/Style.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Loc.h"
#include <algorithm>

namespace otb {
MediaDrop::MediaDrop() : LauncherPanel(L"One TaskBar 미디어", style::Version() == 95 || style::dexStyle ? 32.f : 26.f, Style::Rise) {}

void MediaDrop::SetOutput(const std::wstring& name) {
    if (device == name) {
        return;
    }
    device = name;
    if (Visible() && !(outputOrigin && outputOrigin->Active())) {
        Render();
    }
}

void MediaDrop::Play(const MediaSession::State& media) {
    state = media;
    player.SetExtraKeys(companion?kArt:0,companion?kRepeat:0);
    player.Reset();
    Open();
    if(companion) PaceCompanion(); else player.Update(surface.Handle(), true, state);
}

void MediaDrop::Update(const MediaSession::State& media) {
    state = media;
    if (!Visible()) {
        return;
    }
    if (!state.active) {
        Close();
        return;
    }
    if (outputOrigin && outputOrigin->Active()) {
        return;
    }
    if(companion) PaceCompanion(); else player.Update(surface.Handle(), true, state);
    Render();
}

D2D1_SIZE_F MediaDrop::Preferred() {
    if(companion) return D2D1::SizeF(324,178);
    return Reference95() || style::dexStyle ? D2D1::SizeF(464, 154) : D2D1::SizeF(352, 164);
}

D2D1_POINT_2F MediaDrop::Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) {
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(PlacementMonitor(), &monitor);
    const bool centered = (companion || Reference95()) && anchorCenter != 0;
    float x = ((centered ? anchorCenter : anchorRight) - monitor.rcMonitor.left) / surface.Scale() - w * (centered ? .5f : 1.f);
    return D2D1::Point2F(std::clamp(x, 8.f, std::max(8.f, screenWidth - w - 8)), (companion?8.f:TopBar::PanelTop()) / Density());
}

void MediaDrop::Content(ID2D1DeviceContext* context) {
    if (companion) { CompanionContent(context); return; }
    MediaCard::Hooks hooks{[this, context](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
                              LauncherPanel::Press(context, id, rect, body);
                          }, [this](int id, const D2D1_RECT_F& rect) { Spot(id, rect); }};
    hooks.over = Unveiled(D2D1::RectF(0, 0, width, height));
    player.Draw(context, D2D1::RectF(0, 0, width, height), radius, state, device, surface.Scale(), hooks);
}

void MediaDrop::Pressed(int id) {
    if(companion && id==kTheater) { Close(); if(openFullscreen)openFullscreen(); return; }
    if(id==kArt){if(MediaCard::CanOpen(state))MediaCard::OpenApp(state.appId);return;}
    if (id == kOutput) {
        if (Reference95() && openOutput) {
            openOutput(OutputOrigin());
        } else {
            Close();
            if (openSound) {
                openSound();
            }
        }
    } else {
        player.Run(id, source);
    }
}

Bud MediaDrop::OutputOrigin() {
    RECT bounds{};
    GetWindowRect(Handle(), &bounds);
    if (!outputOrigin) {
        outputOrigin = std::make_unique<ActivityOrigin>([this](float progress) {
            surface.SetPresentation(progress < 0 ? 1.f : 1.f - progress, progress < 0);
            if (progress >= 0) {
                player.Stop(Handle());
            } else if (Visible()) {
                player.Update(Handle(), true, state);
                Render();
            }
        });
    }
    Bud origin = outputOrigin->From(bounds, Bud::Attachment::Top);
    origin.keepSourceWidth = false;
    return origin;
}

void MediaDrop::Leaving() {
    player.CancelSeek();
    outputOrigin.reset();
    surface.SetPresentation(1, true);
    player.Stop(Handle());
}

bool MediaDrop::Enabled(int id) const {
    return companion && id==kTheater ? bool(openFullscreen) : player.Enabled(id, state);
}

bool MediaDrop::Pointer(UINT message, float x, float y) {
    if (message == WM_LBUTTONDOWN && player.Down(x, y, state)) {
        SetCapture(surface.Handle());
        Render();
        return true;
    }
    if (!player.Seeking()) {
        return false;
    }
    if (message == WM_MOUSEMOVE) {
        player.Move(x);
    }
    if (message == WM_LBUTTONUP) {
        player.Up(x, source);
        ReleaseCapture();
    }
    Render();
    return true;
}

bool MediaDrop::Extra(UINT message, WPARAM w, LPARAM, LRESULT&) {
    if (message == WM_SHOWWINDOW && !w) {
        player.Stop(surface.Handle());
    }
    if (message != WM_TIMER || w != player.Timer()) {
        return false;
    }
    if (player.Tick(surface.Handle(), Visible(), state)) {
        Render();
    }
    return true;
}
}  // namespace otb
