#include "dock/MediaDrop.h"
#include "dock/TopBar.h"
#include "ui/Style.h"
#include <algorithm>

namespace otb {
MediaDrop::MediaDrop() : LauncherPanel(L"One TaskBar 미디어", style::dexStyle ? 32.f : 26.f, Style::Rise) {}

void MediaDrop::SetOutput(const std::wstring& name) {
    if (device == name) {
        return;
    }
    device = name;
    if (Visible()) {
        Render();
    }
}

void MediaDrop::Play(const MediaSession::State& media) {
    state = media;
    player.Reset();
    Open();
    player.Update(surface.Handle(), true, state);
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
    player.Update(surface.Handle(), true, state);
    Render();
}

D2D1_SIZE_F MediaDrop::Preferred() {
    return style::dexStyle ? D2D1::SizeF(464, 154) : D2D1::SizeF(352, 164);
}

D2D1_POINT_2F MediaDrop::Position(float w, float, float screenWidth, float, const D2D1_RECT_F&) {
    float x = anchorRight / surface.Scale() - w;
    return D2D1::Point2F(std::clamp(x, 8.f, std::max(8.f, screenWidth - w - 8)), TopBar::PanelTop() / Density());
}

void MediaDrop::Content(ID2D1DeviceContext* context) {
    MediaCard::Hooks hooks{[this, context](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
                              LauncherPanel::Press(context, id, rect, body);
                          }, [this](int id, const D2D1_RECT_F& rect) { Spot(id, rect); }};
    player.Draw(context, D2D1::RectF(0, 0, width, height), radius, state, device, surface.Scale(), hooks);
}

void MediaDrop::Pressed(int id) {
    if (id == kOutput) {
        Close();
        if (openSound) {
            openSound();
        }
    } else {
        player.Run(id, source);
    }
}

bool MediaDrop::Enabled(int id) const {
    return player.Enabled(id, state);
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
