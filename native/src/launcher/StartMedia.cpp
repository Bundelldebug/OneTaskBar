#include "launcher/StartMenu.h"

#include <algorithm>
#include "core/Json.h"
#include "shell/Pins.h"
#include "ui/Style.h"

namespace otb {
StartMenu::~StartMenu() { StopPlayback(); }

void StartMenu::StartPlayback() {
    StopPlayback();
    folded = false;
    if (!Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["StartMenuMedia"].Bool(false)) return;
    playback = std::make_unique<MediaSession>(surface.Handle());
    audio = std::make_unique<AudioWatcher>(surface.Handle());
    track = playback->Read();
    player.Reset(.08);
    player.Update(surface.Handle(), track.active, track);
}

void StartMenu::StopPlayback() {
    player.Stop(surface.Handle());
    playback.reset();
    audio.reset();
    track = {};
    mediaColumn = 0;
}

void StartMenu::FitPlayback(float baseWidth) {
    mainWidth = baseWidth;
    mediaColumn = 0;
    if (!track.active || folded) return;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(PlacementMonitor(), &info);
    float room = (info.rcWork.right - info.rcWork.left) / surface.Scale() - 32;
    if (style::DockVertical()) room -= style::DockReserved();
    if (room < 462 + sideWidth) return;
    mediaColumn = sideWidth;
    mainWidth = std::min(baseWidth, room - sideWidth);
}

D2D1_RECT_F StartMenu::SidePane(bool left) const {
    const float right = left ? width - mainWidth : width - sideMargin;
    return D2D1::RectF(right - (sideWidth - sideMargin), sideMargin, right, height - sideMargin);
}

void StartMenu::DrawPlayback(ID2D1DeviceContext* context, const D2D1_RECT_F& card) {
    const auto first = SpotCount();
    MediaCard::Hooks hooks;
    hooks.press = [&](int id, const D2D1_RECT_F& area, const std::function<void()>& paint) {
        Press(context, id, area, paint);
    };
    hooks.spot = [&](int id, const D2D1_RECT_F& area) { Spot(id, area); };
    hooks.over = Unveiled(card);
    player.Draw(context, card, sideRadius, track, audio ? audio->DeviceName() : L"", surface.Scale(), hooks, true);
    ClipSpots(first, D2D1::RectF(0, 0, width, height));
}

bool StartMenu::PlaybackMessage(UINT message, WPARAM timer) {
    // A close can reverse before the surface hides. Keep playback alive
    // through the reversal, and release subscriptions on the actual hide.
    if (message == WM_SHOWWINDOW && !timer) StopPlayback();
    if (message == WM_CAPTURECHANGED) player.CancelSeek();
    if (message == WM_TIMER && timer == player.Timer()) {
        if (player.Tick(surface.Handle(), Visible() && track.active, track)) RenderSoon();
        return true;
    }
    if (message == AudioWatcher::kDeviceMessage && audio) {
        audio->Rebind();
        if (Visible()) Render();
        return true;
    }
    if (message != MediaSession::kMediaMessage || !playback) return false;
    auto state = playback->Read();
    if (track.version == state.version && track.active == state.active) return true;
    const bool changed = state.active != track.active || bool(state.cover) != bool(track.cover);
    track = std::move(state);
    player.Update(surface.Handle(), Visible() && track.active, track);
    if (changed) Refit();
    else if (Visible()) Render();
    return true;
}

bool StartMenu::PlaybackCommand(int id) {
    if (id < Output || id > Art) return false;
    if (id == Fold) {
        folded = true;
        Refit();
    } else if (id == Art && MediaCard::CanOpen(track)) {
        const auto app = track.appId;
        Close();
        MediaCard::OpenApp(app);
    } else if (id == Output) {
        if (openOutput) openOutput();
    } else if (player.Enabled(id, track)) {
        player.Run(id, playback.get());
    }
    return true;
}

bool StartMenu::Pointer(UINT message, float x, float y) {
    if (mediaColumn && x < mainLeft && message == WM_LBUTTONDOWN && player.Down(x, y, track)) {
        SetCapture(surface.Handle());
        Render();
        return true;
    }
    if (player.Seeking()) {
        if (message == WM_MOUSEMOVE) player.Move(x);
        if (message == WM_LBUTTONUP) player.Up(x, playback.get());
        if (message == WM_CANCELMODE) player.CancelSeek();
        if (!player.Seeking() && GetCapture() == surface.Handle()) ReleaseCapture();
        Render();
        return true;
    }
    return drag.Pointer(message, x, y);
}
}
