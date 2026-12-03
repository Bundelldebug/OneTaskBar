#include "custom/Look.h"
#include "launcher/NowBar.h"
#include "ui/TouchInput.h"

#include "ui/GlassMenu.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "ui/Style.h"
#include "ui/FluidLook.h"
#include "ui/ArtworkPalette.h"
#include "ui/Loc.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

constexpr float kCompact = 44, kMargin = 12, kRadius = 22, kStatusWidth = 306;
constexpr double kOmega = 36;
NowBar* hooked = nullptr;

double Smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

}  // namespace

NowBar::NowBar(std::function<float()> start, std::function<float()> top, NowBar* shared)
    : sourceBar(shared), dockStart(std::move(start)), dockTop(std::move(top)) {
    surface.reset(new Surface(L"One TaskBar · media player", false, true));
    surface->OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    HWND window = surface->Handle();
    session = shared ? shared->session : std::make_shared<MediaSession>(window);
    audio.reset(new AudioWatcher(window));
    player.EnableRipple(true);  // a new cover comes in as a wave
}

HWND NowBar::Handle() const { return surface->Handle(); }
MONITORINFO NowBar::Screen() const {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
    return info;
}

NowBar::~NowBar() {
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&sweep);
    FrameClock::Instance().Stop(&leaveTime);
    FrameClock::Instance().Stop(&waveFrames);
    FrameClock::Instance().Stop(&mediaWidth);
    FrameClock::Instance().Stop(&activity);
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

void NowBar::ProbeShow(bool open, bool cover) {
    probe = true;
    media = MediaCard::Sample();
    if (!cover) media.cover.Reset();
    Refresh();
    SetExpanded(open);
}

// the chips lay out the row: the capsule takes the place they give it, and the player opens centred
// on that place.
NowBar::Box NowBar::Fit(bool open) const {
    Box alone = FitAlone(open);
    float at = slot && !inside && !style::DockVertical() && !style::DockAtTop() ? slot() : -1;
    if (at < 0) return alone;
    bool small = round && round();
    if (!open) return Box{at, alone.y, small ? kCompact : alone.w, alone.h};
    MONITORINFO info = Screen();
    float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / surface->Scale();
    float width = small ? kCompact : FitAlone(false).w;
    alone.x = std::clamp(at + width / 2 - alone.w / 2, 12.f, std::max(12.f, screenWidth - alone.w - 12));
    return alone;
}

void NowBar::Unfade() {
    surface->SetContentMotion(1, 1, .5f, .5f, 0);
    surface->SetPlateOpacity(1);
    surface->SetBackdropOpacity(1);
}

void NowBar::ReloadSoon() { SetTimer(surface->Handle(), 6, 350, nullptr); }

void NowBar::Replace() {
    if (shown && !expanded && !reorderDrag && !leavingMedia) Retarget(Fit(false), true);
}

NowBar::Box NowBar::FitAlone(bool open) const {
    // NowBarLayout.Fit, bottom dock: the capsule on the dock's line from 12 in, as wide as its title needs (132 at
    // least) up to 24 before the start piece and the status pill's width; the player 8 above it (below at a top dock), 400 wide, 130 high or
    // the large cover (120 to 288, by the room above) + 178.
    MONITORINFO info = Screen();
    float s = surface->Scale();
    float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / s;
    if (style::DockVertical()) {
        float screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / s;
        float wide = std::max(1.f, std::min(400.f, screenWidth - 104));
        float poster = largeCover && media.cover ? std::max(0.f, std::min({288.f, wide - 56, screenHeight - 202})) : 0;
        if (poster < 120) poster = 0;
        float tall = poster > 0 ? poster + 178 : std::min(130.f, screenHeight - 24);
        bool left = style::dockEdge == 0;
        if (open) return Box{left ? 80.f : screenWidth - 80 - wide, 12, wide, tall};
        return Box{left ? 12.f : screenWidth - 56, 12, 44, sideCapsule ? 88.f : 44.f};
    }
    // The dock gives monitor DIPs; the bar is drawn at the dock size (NowBar.dockZoom).
    float zoom = style::DockZoom();
    // inside the status capsule, 76 % high, 8 in from its left; the player opens above it.
    float insideAt = inside && insideLeft ? insideLeft() : -1;
    if (inside && insideAt >= 0) {
        float k = .76f, cyTop = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
        float x = insideAt / zoom + 8, h = kCompact * k;
        if (!open) return Box{x, cyTop + (kCompact - h) / 2, insideWidth, h};
        float popupWidth = std::max(1.f, std::min(400.f, screenWidth - 24));
        float popupHeight = std::min(130.f, std::max(100.f, cyTop - 8 - 12));
        // centred on the capsule.
        float px = std::clamp(x + insideWidth / 2 - popupWidth / 2, 12.f, std::max(12.f, screenWidth - popupWidth - 12));
        // the player opens where the capsule is (its foot on the capsule's), not lifted above it.
        return Box{px, std::max(12.f, cyTop + kCompact - popupHeight), popupWidth, popupHeight};
    }
    float startX = dockStart ? dockStart() / zoom : screenWidth / 2, cy = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
    // apps at the left leave a free span between them and the status capsule; the
    // capsule sits at the screen's middle within it and the player opens centred.
    if (!inside && !style::DockAtTop() && freeSpan && freeSpan(spanLeft, spanRight)) {
        float freeLeft = spanLeft / zoom + 12, freeRight = spanRight / zoom - 12;
        if (freeRight - freeLeft > 96) {
            std::wstring name = media.title.empty() ? L"미디어" : media.title;
            float want = std::min(std::min(kStatusWidth, freeRight - freeLeft), mediaWidth);
            float popupWide = std::max(1.f, std::min(400.f, screenWidth - 24));
            float popupTall = std::min(130.f, std::max(100.f, cy - 8 - 12));
            // the media and the live chips after it are centred together.
            float taken = reserve ? reserve(freeRight - freeLeft, true) : 0.f;
            float group = want + taken;
            float left = std::clamp((screenWidth - group) / 2, freeLeft, std::max(freeLeft, freeRight - group));
            // ... and the player opens from the capsule itself: from its left, its foot on the capsule's.
            if (open)
                return Box{std::clamp(left + want / 2 - popupWide / 2, 12.f, std::max(12.f, screenWidth - popupWide - 12)), std::max(12.f, cy + kCompact - popupTall), popupWide,
                           popupTall};
            return Box{left, cy, want, kCompact};
        }
    }
    float gap = std::max(1.f, startX - 24);
    float taken = reserve ? reserve(gap, true) : 0.f;
    float limit = std::max(1.f, std::min(kStatusWidth, gap - taken));
    std::wstring title = media.title.empty() ? L"미디어" : media.title;
    float textWidth = TextWidth(title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    // a fixed width (NowBarMediaWidth); a longer title runs.
    float compact = limit < 84 ? std::min(kCompact, limit) : std::min(limit, mediaWidth);
    (void)textWidth;
    float popupWidth = std::max(1.f, std::min(400.f, screenWidth - 24));
    float cover = largeCover && media.cover ? std::max(0.f, std::min(288.f, std::min(popupWidth - 56, cy - 178 - 8 - 12))) : 0;
    if (cover < 120) cover = 0;
    float popupHeight = cover > 0 ? cover + 178 : std::min(130.f, std::max(100.f, cy - 8 - 12));
    if (style::DockAtTop()) {
        float screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / s;
        float below = cy + kCompact + 8, room = screenHeight - below - 12;
        cover = largeCover && media.cover ? std::max(0.f, std::min(288.f, std::min(popupWidth - 56, room - 178))) : 0;
        if (cover < 120) cover = 0;
        popupHeight = cover > 0 ? cover + 178 : std::min(130.f, std::max(100.f, room));
    }
    // the capsule (with the chips after it) is centred in its room before the start piece, and the
    // player opens centred on the capsule.
    float capsuleX = kMargin + std::max(0.f, (gap - compact - taken) / 2);
    float openX = std::clamp(capsuleX + compact / 2 - popupWidth / 2, 12.f, std::max(12.f, screenWidth - popupWidth - 12));
    if (style::DockAtTop() && open) return Box{openX, cy + kCompact + 8, popupWidth, popupHeight};
    if (open) return Box{openX, std::max(12.f, cy + kCompact - popupHeight), popupWidth, popupHeight};
    return Box{capsuleX, cy, compact, kCompact};
}

void NowBar::Refresh() {
    // ShowNowBar / NowBarLargeCover from the C# settings; the bar shows while something plays or is paused.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // The Dex bar has no room beside it; the media is in the top bar's chip.
    enabled = settings["ShowNowBar"].Bool(true) && !style::dexStyle;
    largeCover = settings["NowBarLargeCover"].Bool(false);
    sideCapsule = style::DockVertical() && style::Glass95() && settings["NowBarSideCapsule"].Bool(false);
    surface->SetZoom(style::DockZoom());
    surface->UseMonitorDpi(monitor ? monitor() : style::DockMonitor());
    if (sourceBar) media = sourceBar->media;
    else if (!probe && session) media = session->Read();
    outlined = settings["NowBarOutline"].Bool(true);
    mediaWidth = float(std::clamp(settings["NowBarMediaWidth"].Number(220), 160.0, 360.0));
    // a test media capsule (settings: 더미 미디어 플레이어) while nothing really plays.
    if (!media.active && settings["NowBarDummyMedia"].Bool(false)) {
        media = MediaCard::Sample();
        media.title = L"테스트 미디어 · One TaskBar";
        media.artist = L"더미";
    }
    // a player between two tracks reports itself stopped for a moment (pressing next, or the track ending):
    // the capsule stays as it was for up to 2.5 s instead of leaving and coming back.
    if (media.active) {
        heldMedia = media;
        inactiveSince = 0;
    } else if (shown && !leavingMedia && heldMedia.active && enabled && !concealed && !(yielded && yielded())) {
        ULONGLONG now = GetTickCount64();
        if (!inactiveSince) inactiveSince = now;
        if (now - inactiveSince < 2500) {
            MediaSession::State keep = heldMedia;
            if (!media.title.empty()) {
                keep.title = media.title;
                keep.artist = media.artist;
            }
            if (media.cover) keep.cover = media.cover;
            keep.playing = false;
            media = keep;
            SetTimer(surface->Handle(), 5, 300, nullptr);
        } else {
            heldMedia = MediaSession::State{};
        }
    }
    bool wanted = enabled && media.active && !concealed && !(yielded && yielded());
    // Custom MediaBesideTray: only with the apps at the left, at the bottom.
    inside = insideLeft && settings["MediaBesideTray"].Bool(false) && settings["DockAppsLeft"].Bool(false) && !style::DockVertical() && !style::DockAtTop() && !style::dexStyle;
    if (inside) {
        std::wstring name = media.title.empty() ? L"미디어" : media.title;
        float natural = std::max(132.f, TextWidth(name, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64) * .76f;
        insideWidth = std::clamp(std::ceil(natural / 4) * 4, 96.f, 184.f);
    }
    if (insideChanged) insideChanged(wanted && inside ? insideWidth : 0.f);
    bool centred = !inside && freeSpan && freeSpan(spanLeft, spanRight);
    if (spaceChanged) spaceChanged(wanted && !inside && !centred ? (sideCapsule ? 88.f : 44.f) : 0.f);
    // the media capsule leaves with a movement — it draws in to a round at its cover and the round
    // closes (Fluid: the round swells a little first); coming back meanwhile picks up from there.
    if (wanted && leavingMedia) {
        FrameClock::Instance().Stop(&leaveTime);
        leavingMedia = false;
        compactFade = 1;
        Unfade();
    }
    if (!wanted && shown && !expanded && style::Animations() && !leaveDone) {
        if (!leavingMedia) {
            leavingMedia = true;
            FrameClock::Instance().Stop(this);
            moving = false;
            leaveFrom = current;
            leaveTime = 0;
            FrameClock::Instance().Run(&leaveTime, [this](double seconds) {
                // it goes gently — a little smaller about its middle as it fades, in one piece (the glass
                // with it), in .25 s.
                leaveTime += seconds * style::Pace();
                double length = .25;
                float p = float(std::clamp(leaveTime / length, 0.0, 1.0));
                float k = 1 - (1 - p) * (1 - p) * (1 - p);
                current = leaveFrom;
                Place();
                Paint();
                float ox = host.w > 0 ? (leaveFrom.x + leaveFrom.w / 2 - host.x) / host.w : .5f;
                float oy = host.h > 0 ? (leaveFrom.y + leaveFrom.h / 2 - host.y) / host.h : .5f;
                surface->SetContentMotion(1 - k, 1 - .15f * k, ox, oy, 0);
                surface->SetPlateOpacity(1 - k);
                surface->SetBackdropOpacity(1 - k);
                if (moved) moved();
                if (p < 1) return true;
                leavingMedia = false;
                leaveDone = true;
                compactFade = 1;
                Refresh();
                Unfade();
                leaveDone = false;
                return false;
            });
        }
        if (observed) observed();
        if (mediaChanged) mediaChanged();
        return;
    }
    if (!wanted) {
        if (shown) {
            FrameClock::Instance().Stop(this);
            FrameClock::Instance().Stop(&activity);
            moving = false;
            if (expanded) SetExpanded(false);
            surface->Hide();
            shown = false;
            capsuleTitle.Rest();
            KillTimer(surface->Handle(), 3);
            titleTimer = false;
            player.Stop(surface->Handle());
        }
        if (observed) observed();
        if (mediaChanged) mediaChanged();
        if (placed) placed();
        return;
    }
    // The player's large cover follows the track.
    Box opened = Fit(true);
    player.SetPoster(opened.h > 178 ? opened.h - 178 : 0);
    if (!shown) {
        // A new bar grows from a circle at its place into its capsule.
        shown = true;
        expanded = false;
        compactFade = 1;
        playerFade = 0;
        Box folded = Fit(false);
        current = Box{folded.x, folded.y, kCompact, kCompact};
        host = Box{};
        Place();
        Paint();
        surface->Show();
        Retarget(folded);
    } else {
        Retarget(Fit(expanded));
    }
    player.Update(surface->Handle(), expanded, media);
    UpdateActivity();
    // the turn dots fade away by themselves.
    if (dotsAlpha && dotsAlpha() > 0 && !FrameClock::Instance().Running(&mediaWidth))
        FrameClock::Instance().Run(&mediaWidth, [this](double) {
            if (shown && !moving) Paint();
            return dotsAlpha && dotsAlpha() > 0;
        });
    if (!moving) Paint();
    if (observed) observed();
    if (mediaChanged) mediaChanged();
    if (placed) placed();
}

NowBar::Line NowBar::DockLine() const {
    Line line;
    line.shown = enabled && !concealed;
    line.media = shown;
    MONITORINFO info = Screen();
    float zoom = style::DockZoom(), s = surface->Scale();
    float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / s;
    if (style::DockVertical()) {
        line.right = style::dockEdge == 0 ? 12.f : screenWidth - 56;
        line.bottom = 12 + (shown ? (sideCapsule ? 88.f : 44.f) : 0.f);
        line.gap = 1000;
        return line;
    }
    // the chips go after the capsule where it is now (they follow it while it moves); while the player
    // is open, after where it folds to.
    Box now = shown && !expanded && playerFade <= 0 ? current : Fit(false);
    float startX = dockStart ? dockStart() / zoom : screenWidth / 2;
    line.gap = std::max(1.f, startX - 24);
    line.top = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
    // apps at the left: the chips go in the free span between the apps and the status capsule — after the
    // media capsule when it is there, centred in the span when the media sits in the status capsule or is absent.
    // the row's room, its middle and the capsule's folded width, for the chips to lay out the row.
    line.mediaWidth = shown && !inside ? FitAlone(false).w : 0;
    line.roomLeft = kMargin;
    line.roomRight = kMargin + line.gap;
    line.middle = kMargin + line.gap / 2;
    line.media = shown && !inside;
    if (!style::DockAtTop() && freeSpan && freeSpan(spanLeft, spanRight)) {
        float freeLeft = spanLeft / zoom + 12, freeRight = spanRight / zoom - 12;
        if (freeRight - freeLeft > 60) {
            line.roomLeft = freeLeft;
            line.roomRight = freeRight;
            line.middle = std::clamp(screenWidth / 2, freeLeft, freeRight);
            if (shown && !inside) {
                line.right = now.x + now.w;
                line.gap = std::max(1.f, freeRight - now.x);
            } else {
                line.media = false;
                line.origin = freeLeft;
                line.gap = freeRight - freeLeft;
                line.centre = true;
            }
            return line;
        }
    }
    if (shown) {
        line.right = now.x + now.w;
    } else {
        // without the media, the chips are centred in the room before the start piece.
        line.origin = kMargin;
        line.centre = true;
        line.middle = kMargin + line.gap / 2;
    }
    return line;
}

bool NowBar::FlightTarget(HMONITOR on, RECT& rect) const {
    if (!shown || expanded) return false;
    MONITORINFO info = Screen();
    if (on && MonitorFromRect(&info.rcMonitor, MONITOR_DEFAULTTONEAREST) != on) return false;
    // A press on the cover folds the player and opens the app at once: while folding, the place it folds to.
    const Box box = receiving ? rest : moving ? Fit(false) : current;
    float s = surface->Scale();
    rect.left = info.rcMonitor.left + LONG(box.x * s + .5f);
    rect.top = info.rcMonitor.top + LONG(box.y * s + .5f);
    rect.right = rect.left + LONG(box.w * s + .5f);
    rect.bottom = rect.top + LONG(box.h * s + .5f);
    return rect.right > rect.left && rect.bottom > rect.top;
}

void NowBar::FlightBump(double progress, POINT source) {
    if (progress < 0) {
        if (!receiving) return;
        receiving = false;
        current = rest;
    } else {
        if (!shown || expanded || (moving && !receiving) || !style::Animations()) return;
        if (!receiving) {
            rest = current;
            receiving = true;
        }
        double t = std::clamp((progress - .50) / .50, 0.0, 1.0);
        double bump = 64 * t * t * t * (1 - t) * (1 - t) * (1 - t), stretch = 1 + .075 * bump;
        bool flat = rest.w >= rest.h;
        double w = rest.w * (flat ? stretch : 1 / stretch), h = rest.h * (flat ? 1 / stretch : stretch);
        MONITORINFO info = Screen();
        float s = surface->Scale();
        double dx = (source.x - info.rcMonitor.left) / s - rest.x - rest.w / 2, dy = (source.y - info.rcMonitor.top) / s - rest.y - rest.h / 2;
        double length = std::hypot(dx, dy);
        double nudge = length > 0 ? 2 * bump / length : 0;
        current = Box{float(rest.x + (rest.w - w) / 2 + dx * nudge), float(rest.y + (rest.h - h) / 2 + dy * nudge), float(w), float(h)};
    }
    if (!shown) return;
    Place();
    Paint();
}

void NowBar::UpdateActivity() {
    bool active = sideCapsule && shown && !expanded && media.playing && style::Animations();
    if (!active) {
        FrameClock::Instance().Stop(&activity);
        return;
    }
    if (FrameClock::Instance().Running(&activity)) return;
    FrameClock::Instance().Run(&activity, [this](double seconds) {
        activityTime += seconds;
        FrameDraw(false);
        return sideCapsule && shown && !expanded && media.playing && style::Animations();
    });
}

void NowBar::Retarget(const Box& box, bool bounce) {
    if (receiving) {
        current = rest;
        receiving = false;
    }
    bool sameTarget = std::abs(box.x - target.x) < .1f && std::abs(box.y - target.y) < .1f &&
                      std::abs(box.w - target.w) < .1f && std::abs(box.h - target.h) < .1f;
    bool sameCurrent = std::abs(box.x - current.x) < .1f && std::abs(box.y - current.y) < .1f &&
                       std::abs(box.w - current.w) < .1f && std::abs(box.h - current.h) < .1f;
    if (sameTarget && (moving || sameCurrent)) return;
    from = current;
    target = box;
    springTime = 0;
    bouncy = bounce && !expanded;
    if (moving) return;
    moving = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        // NowBar.Frame: one critically damped spring (omega 36) from where the shape was to where it should be;
        // the capsule's words fade out in 90 ms / in in 160, the player's content in in 210 / out in 90.
        springTime += seconds * style::Pace();
        auto spring = [](double time, double omega) { return time <= 0 ? 0.0 : 1 - (1 + omega * time) * std::exp(-omega * time); };
        double t = springTime, across = spring(t, kOmega), down = across;
        // The Fluid UI pours: opening widens first and then rises, folding drops first and then narrows.
        if (style::FluidMotion()) {
            across = expanded ? spring(t, 30) : spring(t - .05, 30);
            down = expanded ? spring(t - .04, 28) : spring(t, 34);
        }
        bool settled = std::min(across, down) > .998;
        // a new place in the row (or round <-> full) settles with a little bounce — plain about 5 % past,
        // Fluid about 12 %.
        if (bouncy) {
            double zeta = style::FluidMotion() ? .55 : .69, omega = 22, damped = omega * std::sqrt(1 - zeta * zeta);
            double v = 1 - std::exp(-zeta * omega * t) * (std::cos(damped * t) + zeta / std::sqrt(1 - zeta * zeta) * std::sin(damped * t));
            across = down = v;
            settled = t > 4.6 / (zeta * omega);
        }
        if (settled) across = down = 1;
        current = Box{float(from.x + (target.x - from.x) * across), float(from.y + (target.y - from.y) * down),
                      float(from.w + (target.w - from.w) * across), float(from.h + (target.h - from.h) * down)};
        double since = (FrameClock::Paced() - fadeAt) * style::Pace();
        // the two overlap (the new begins before the old is gone), so the shape is never left empty.
        compactFade = float(expanded ? 1 - Smooth((since - .03) / .12) : Smooth((since - .04) / .16));
        playerFade = float(expanded ? Smooth((since - .02) / .2) : 1 - Smooth(since / .12));
        FrameDraw(true);
        if (moved && !expanded && playerFade <= 0) moved();
        bool fading = since < (style::FluidMotion() ? .4 : .26);
        if (settled && !fading) {
            moving = false;
            Place();
            if (inside) Raise();
            return false;
        }
        return true;
    });
}

void NowBar::Raise() {
    if (surface && surface->Visible())
        SetWindowPos(surface->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void NowBar::SetExpanded(bool value) {
    // the opened player is over the chips beside it.
    if (value) Raise();
    if (!shown || expanded == value) return;
    if (value && expanding) expanding();
    if (value && unfolding) unfolding();
    expanded = value;
    fadeAt = FrameClock::Paced();
    spots.clear();
    if (value) {
        player.Reset(.08);
        hooked = this;
        if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &NowBar::OutsideHook, GetModuleHandleW(nullptr), 0);
    } else {
        if (outside) UnhookWindowsHookEx(outside);
        outside = nullptr;
        if (hooked == this) hooked = nullptr;
    }
    player.ringed = true;
    player.Update(surface->Handle(), expanded, media);
    Retarget(Fit(value));
    UpdateActivity();
}

void NowBar::Place() {
    // The window holds the capsule, the player and the shape between them; only the shape takes input.
    Box folded = Fit(false), opened = Fit(true);
    float left = std::min({folded.x, opened.x, current.x}), top = std::min({folded.y, opened.y, current.y});
    float right = std::max({folded.x + folded.w, opened.x + opened.w, current.x + current.w});
    float bottom = std::max({folded.y + folded.h, opened.y + opened.h, current.y + current.h});
    MONITORINFO info = Screen();
    float s = surface->Scale();
    Box next{std::floor(left * s) / s, std::floor(top * s) / s, 0, 0};
    next.w = std::ceil(right * s) / s - next.x;
    next.h = std::ceil(bottom * s) / s - next.y;
    if (next.x != host.x || next.y != host.y || next.w != host.w || next.h != host.h) {
        host = next;
        surface->Place(info.rcMonitor.left + int(host.x * s + .5f), info.rcMonitor.top + int(host.y * s + .5f), int(host.w * s + .5f), int(host.h * s + .5f));
    }
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    surface->SetGlassShape(shape, std::min(kRadius, current.h / 2));
    // The window region is applied at once while the picture follows a frame later: cutting it to a shrinking shape would
    // square off the picture still on screen, so while moving it covers where the shape starts and ends.
    D2D1_RECT_F area = shape;
    if (moving)
        for (const Box& end : {from, target})
            area = D2D1::RectF(std::min(area.left, end.x - host.x), std::min(area.top, end.y - host.y), std::max(area.right, end.x - host.x + end.w),
                               std::max(area.bottom, end.y - host.y + end.h));
    surface->SetInputArea(area);
    // NowBar.ApplyPalette: the glass is the cover's palette (ArtworkPalette.Glass), neutral without a cover.
    if (!toneKnown || paletteOf != media.cover.Get()) {
        paletteOf = media.cover.Get();
        D2D1_COLOR_F next = ArtworkPalette::Read(media.cover.Get()).background;
        // the glass (the bar's own colour) changes with the cover's wave instead of staying the old one
        // until something moved the bar (only a move or an opening placed it again).
        if (toneKnown && style::Animations() && shown) {
            toneFrom = tone;
            toneTo = next;
            toneAt = FrameClock::Paced();
        } else {
            tone = next;
            toneAt = -1;
        }
        toneKnown = true;
    }
    if (toneAt >= 0) {
        double k = std::clamp((FrameClock::Paced() - toneAt) / .55, 0.0, 1.0);
        float e = float(1 - (1 - k) * (1 - k) * (1 - k));
        tone = D2D1::ColorF(toneFrom.r + (toneTo.r - toneFrom.r) * e, toneFrom.g + (toneTo.g - toneFrom.g) * e, toneFrom.b + (toneTo.b - toneFrom.b) * e,
                            toneFrom.a + (toneTo.a - toneFrom.a) * e);
        if (k >= 1) toneAt = -1;
    }
    // Fluid: while it opens, the ring that will make the player rides in a groove in the growing edge; the groove
    // closes as the ring leaves it.
    double opening = (FrameClock::Paced() - fadeAt) * style::Pace() - .08;
    fluid_look::Sheet sheet;
    sheet.box = shape;
    sheet.corner = std::min(kRadius, current.h / 2);
    sheet.at = (shape.left + shape.right) / 2;
    if (style::FluidMotion() && style::Animations() && expanded && fadeAt > 0 && !style::DockVertical() && !style::DockAtTop() && shape.bottom - shape.top > 70)
        sheet.depth = 23 * float(1 - Smooth((opening - .08) / .1));
    Com<ID2D1PathGeometry> carved;
    surface->DrawPlate([&](ID2D1DeviceContext* context) {
        if (sheet.depth > .5f) carved = fluid_look::Membrane(context, sheet);
        D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(tone.r, tone.g, tone.b, 220 / 255.f)},
                                      {1.f, D2D1::ColorF(std::round(tone.r * 255 * .78f) / 255, std::round(tone.g * 255 * .78f) / 255, std::round(tone.b * 255 * .78f) / 255, 220 / 255.f)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> glass;
        context->CreateGradientStopCollection(stops, 2, collection.Put());
        if (collection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, shape.top), D2D1::Point2F(0, shape.bottom)), collection.Get(), glass.Put());
        if (glass) {
            if (carved) context->FillGeometry(carved.Get(), glass.Get());
            else context->FillRoundedRectangle(D2D1::RoundedRect(shape, std::min(kRadius, current.h / 2), std::min(kRadius, current.h / 2)), glass.Get());
        }
        // The Fluid rim, its colours going round as the bar opens or folds.
        if (style::Fluid() && !carved) fluid_look::Rim(context, shape, std::min(kRadius, current.h / 2), 1.2f, current.h * .004f, .75f);
        // the same 1 px rim as the dock pieces — with DockOutline on its own,
        // and always when it sits beside the tray (the C# embedded bar always had it).
        if (outlined) {
            Com<ID2D1SolidColorBrush> line;
            context->CreateSolidColorBrush(style::DockDark() ? D2D1::ColorF(1, 1, 1, 0x66 / 255.f) : D2D1::ColorF(0, 0, 0, 0x48 / 255.f), line.Put());
            if (line && carved) {
                context->DrawGeometry(carved.Get(), line.Get(), 1);
            } else if (line) {
                float r = std::max(0.f, std::min(kRadius, current.h / 2) - .5f);
                context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(shape.left + .5f, shape.top + .5f, shape.right - .5f, shape.bottom - .5f), r, r), line.Get(), 1);
            }
        }
    });
    if (carved) surface->SetGlassOutline(carved.Get());
}

void NowBar::FrameDraw(bool place) {
    framePlace = framePlace || place;
    FrameClock::Instance().Later(this, [this] {
        bool placing = framePlace;
        framePlace = false;
        if (placing) Place();
        Paint();
    });
}

void NowBar::Paint() {
    spots.clear();
    miniKeys.clear();
    // frames for a new cover's wave while it runs.
    // the glass takes a new cover's colour now, not at the next move (it is drawn by Place).
    if (shown && !moving && (paletteOf != media.cover.Get() || toneAt >= 0)) Place();
    struct WaveFrames {
        NowBar* bar;
        ~WaveFrames() {
            if ((bar->player.Rippling() || bar->toneAt >= 0) && !FrameClock::Instance().Running(&bar->waveFrames))
                FrameClock::Instance().Run(&bar->waveFrames, [b = bar](double) {
                    if (b->shown) b->FrameDraw(false);
                    return b->player.Rippling() || b->toneAt >= 0;
                });
        }
    } waveFrames{this};
    if (style::FluidMotion() && style::Animations() && shown && !expanded && media.title != swept) {
        swept = media.title;
        sweepFrom = FrameClock::PacedTicks();
        sweep = 0;
        FrameClock::Instance().Run(&sweep, [this](double) {
            sweep = std::min(1.f, float(FrameClock::PacedTicks() - sweepFrom) * float(style::Pace()) / 800.f);
            if (shown) FrameDraw(false);
            return sweep < 1;
        });
    }
    float s = surface->Scale();
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    std::wstring device = audio ? audio->DeviceName() : L"";
    // The bar is the cover's dark glass in every colour mode, so its words and marks stay light (never the Fluid light
    // mode's dark ink).
    const D2D1_COLOR_F light = D2D1::ColorF(0xF4 / 255.f, 0xF8 / 255.f, 0xF5 / 255.f);
    surface->Draw([&](ID2D1DeviceContext* context) {
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, std::min(kRadius, current.h / 2), std::min(kRadius, current.h / 2)), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(shape, clip.Get()), nullptr);
        // the cover's surface under everything, as strong as the shape is open (the capsule's .2 glow up to
        // the player's .94) — it no longer comes and goes with the fading words, which left the growing shape bare
        // for a moment (the blink).
        float openness = 0;
        {
            Box foldedBox = Fit(false), openedBox = Fit(true);
            float span = openedBox.h - foldedBox.h;
            openness = span > 1 ? std::clamp((current.h - foldedBox.h) / span, 0.f, 1.f) : (expanded ? 1.f : 0.f);
        }
        if (playerFade < 1 || openness < 1) {
            // a new cover's wave starts at the cover (the middle of a round).
            float footY = style::DockVertical() ? shape.top + 22 : style::DockAtTop() ? shape.top + kCompact / 2 : shape.bottom - kCompact / 2;
            bool roundNow = current.w < 84;
            player.SetRippleOrigin(D2D1::Point2F(roundNow ? (shape.left + shape.right) / 2 : shape.left + 24, footY));
            player.DrawSurface(context, shape, std::min(kRadius, current.h / 2), media, (.2f + .8f * openness) * .94f);
        }
        if (playerFade < 1) {
            // The capsule: its glow (the player surface at .2), the cover (28, radius 8; a card with the volume glyph
            // without one) in a 36 column 10 in, the title (12 semibold) centred in the rest.
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), compactFade), nullptr);
            Box folded = Fit(false);
            // inside the status capsule the capsule's content is drawn at 76 % (the same layout, scaled).
            D2D1_MATRIX_3X2_F unscaled;
            context->GetTransform(&unscaled);
            D2D1_RECT_F realShape = shape;
            bool shrunk = inside && current.h < kCompact - .5f;
            if (shrunk) {
                float k = current.h / kCompact;
                context->SetTransform(D2D1::Matrix3x2F::Scale(k, k, D2D1::Point2F(shape.left, shape.top)) * unscaled);
                shape = D2D1::RectF(shape.left, shape.top, shape.left + (shape.right - shape.left) / k, shape.top + kCompact);
                folded.w /= k;
            }
            bool side = style::DockVertical();
            float cy = side ? shape.top + (sideCapsule ? 24 : 22) : style::DockAtTop() ? shape.top + kCompact / 2 : shape.bottom - kCompact / 2;
            float left = shape.left + (side ? 8 : 10);
            bool circle = side || folded.w < 84;
            // the thumbnail is round, following the capsule's curve (as the Galaxy Now Bar).
            D2D1_RECT_F cover = D2D1::RectF(left - 2, cy - 16, left + 30, cy + 16);
            // folded to a round among the chips: the cover in the middle (as a chip's icon, 14 round) with
            // the part of the track played as a ring round it, from the top clockwise (as the chips' progress).
            bool roundSlot = circle && !side && round && round();
            // the part of the track played as a ring round the cover, from the top clockwise (as the
            // chips' progress) — folded to a round among the chips or not; the cover is then 14 round, as a chip's icon.
            bool ringed = !side && media.duration > 1;
            // with the ring, the cover sits on the centre of the capsule's end (22 in), so the ring follows
            // the background's curve with the same gap all round; everything after it moves with it.
            if (ringed && !roundSlot) left = shape.left + kCompact / 2 - 14;
            float coverX = left + 14;
            if (roundSlot) {
                coverX = (shape.left + shape.right) / 2;
                left = coverX - 14;
            }
            // inside the ring the cover is a little smaller (12), so the two do not crowd.
            float coverRadius = ringed ? 12.f : roundSlot ? 14.f : 16.f;
            cover = D2D1::RectF(coverX - coverRadius, cy - coverRadius, coverX + coverRadius, cy + coverRadius);
            if (ringed) {
                double played = std::clamp(media.Current() / media.duration, 0.0, 1.0);
                D2D1_COLOR_F tone = player.Tone();
                Com<ID2D1SolidColorBrush> track, brush;
                context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, .18f), track.Put());
                context->CreateSolidColorBrush(D2D1::ColorF(tone.r, tone.g, tone.b, media.playing ? 1.f : .45f), brush.Put());
                const float ring = 16.5f;
                if (track) context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(coverX, cy), ring, ring), track.Get(), 2.2f);
                Com<ID2D1PathGeometry> path;
                Com<ID2D1GeometrySink> sink;
                if (brush && played > .001 && SUCCEEDED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) && SUCCEEDED(path->Open(sink.Put()))) {
                    float k = float(std::min(played, .9995)), end = -1.5707963f + k * 6.2831853f;
                    sink->BeginFigure(D2D1::Point2F(coverX, cy - ring), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(coverX + ring * std::cos(end), cy + ring * std::sin(end)), D2D1::SizeF(ring, ring), 0,
                                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, k > .5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    context->DrawGeometry(path.Get(), brush.Get(), 2.2f);
                }
            }
            bool wantRing = ringed && shown && !expanded && media.playing;
            if (wantRing != ringTimer) {
                ringTimer = wantRing;
                if (wantRing) SetTimer(surface->Handle(), 4, 1000, nullptr);
                else KillTimer(surface->Handle(), 4);
            }
            if (player.Cover()) {
                draw::Cover(context, player.Cover(), cover, coverRadius);
            } else {
                Com<ID2D1SolidColorBrush> face;
                context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, .12f), face.Put());
                if (face) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(coverX, cy), coverRadius, coverRadius), face.Get());
                glyphs::Draw(context, "volume", light, D2D1::Point2F(coverX, cy), coverRadius);
            }
            if (!circle) {
                std::wstring title = media.title.empty() ? L"미디어" : media.title;
                // "title • artist" as one line, the same type throughout.
                if (!media.title.empty() && !media.artist.empty()) title += L" • " + media.artist;
                // the title raised a little, and previous / play·pause / next under it.
                bool twoLine = !side && media.active;
                if (expanded) capsuleTitle.Rest();
                else if (twoLine)
                    // The title and the keys under it share the room right of the cover, both centred in it.
                    capsuleTitle.Draw(context, title, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left + 38, cy - 19, shape.right - 14, cy - 3), light, true);
                else capsuleTitle.Draw(context, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left + 36, cy - 12, shape.right - 10, cy + 12), light, false);
                if (twoLine && !expanded) {
                    float k = shrunk ? current.h / kCompact : 1.f;
                    auto real = [&](const D2D1_RECT_F& r) {
                        return shrunk ? D2D1::RectF(realShape.left + (r.left - shape.left) * k, realShape.top + (r.top - shape.top) * k,
                                                    realShape.left + (r.right - shape.left) * k, realShape.top + (r.bottom - shape.top) * k)
                                      : r;
                    };
                    const char* marks[3] = {"previous", media.playing ? "pause" : "play", "next"};
                    int ids[3] = {kMiniPrevious, kMiniPlay, kMiniNext};
                    float middle = (left + 38 + shape.right - 14) / 2;
                    for (int i = 0; i < 3; ++i) {
                        // larger keys (15 / 14), further apart, with larger presses.
                        D2D1_POINT_2F at = D2D1::Point2F(middle + (i - 1) * 34.f, cy + 9);
                        if (at.x + 10 > shape.right - 8) break;
                        float pressedFade = down == ids[i] ? .55f : .95f;
                        glyphs::Draw(context, marks[i], D2D1::ColorF(light.r, light.g, light.b, pressedFade), at, i == 1 ? 15.f : 14.f);
                        miniKeys.push_back(Spot{real(D2D1::RectF(at.x - 16, at.y - 11, at.x + 16, at.y + 12)), ids[i]});
                    }
                }
            }
            // with the items in one bar, dots along its foot say how many and which.
            if (stackDots && !side) {
                auto [count, index] = stackDots();
                // only for a moment after a turn.
                float shownDots = dotsAlpha ? dotsAlpha() : 1.f;
                if (count > 1 && shownDots > 0) {
                    Com<ID2D1SolidColorBrush> dot;
                    context->CreateSolidColorBrush(light, dot.Put());
                    float middle = (shape.left + shape.right) / 2, foot = shape.bottom - 3.5f;
                    for (int i = 0; dot && i < count && i < 8; ++i) {
                        dot->SetOpacity((i == index ? .95f : .35f) * shownDots);
                        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(middle + (i - (count - 1) / 2.f) * 6, foot), 1.6f, 1.6f), dot.Get());
                    }
                }
            }
            if (sideCapsule) {
                Com<ID2D1SolidColorBrush> ink;
                context->CreateSolidColorBrush(light, ink.Put());
                if (ink) {
                    for (int i = 0; i < 4; ++i) {
                        float high = float(4 + (media.playing ? (std::sin(activityTime * 6 + i * 1.3) + 1) * 7 : 0));
                        float x = shape.left + 12 + i * 6, y = shape.top + 66;
                        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y - high / 2, x + 3, y + high / 2), 1.5f, 1.5f), ink.Get());
                    }
                }
            }
            context->PopLayer();
            if (shrunk) {
                context->SetTransform(unscaled);
                shape = realShape;
            }
            // A new track arrives under a light running along the capsule.
            if (sweep < 1) fluid_look::Sweep(context, shape, kRadius, sweep);
            // Folding: the ring carries the player back into the capsule and settles round the cover.
            double folding = (FrameClock::Paced() - fadeAt) * style::Pace();
            if (style::FluidMotion() && style::Animations() && !expanded && fadeAt > 0 && folding < .38) {
                float k = float(Smooth((folding - .03) / .2));
                D2D1_POINT_2F middle = D2D1::Point2F((shape.left + shape.right) / 2, (shape.top + shape.bottom) / 2);
                D2D1_POINT_2F home = D2D1::Point2F(left + 14, cy);
                if (folding < .24) {
                    fluid_look::Orb(context, D2D1::Point2F(middle.x + (home.x - middle.x) * k, middle.y + (home.y - middle.y) * k), 11, float(folding) * 3);
                } else {
                    float settle = float(Smooth((folding - .24) / .14));
                    float radius = 11 + 5 * settle;
                    fluid_look::Rim(context, D2D1::RectF(home.x - radius, home.y - radius, home.x + radius, home.y + radius), radius, 2.4f,
                                    float(folding) * 3, 1 - settle);
                }
            }
            if (!expanded) spots.push_back(Spot{side ? shape : style::DockAtTop() ? D2D1::RectF(shape.left, shape.top, shape.right, shape.top + kCompact) : D2D1::RectF(shape.left, shape.bottom - kCompact, shape.right, shape.bottom), kCapsule});
            // the small media keys sit over the capsule's own press.
            if (!expanded) spots.insert(spots.end(), miniKeys.begin(), miniKeys.end());
        }
        if (playerFade > 0) {
            // The player keeps its own size and rises with the shape's bottom; the shape cuts it while it moves.
            Box opened = Fit(true);
            D2D1_RECT_F card = style::DockAtTop() || style::DockVertical() ? D2D1::RectF(shape.left, shape.top, shape.left + opened.w, shape.top + opened.h) : D2D1::RectF(shape.left, shape.bottom - opened.h, shape.left + opened.w, shape.bottom);
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), playerFade), nullptr);
            MediaCard::Hooks hooks;
            hooks.press = [&](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
                if (expanded) spots.push_back(Spot{rect, id});
                body();
            };
            hooks.spot = [&](int id, const D2D1_RECT_F& rect) {
                if (expanded) spots.push_back(Spot{rect, id});
            };
            player.SetRippleOrigin(D2D1::Point2F(-1, -1));  // the card's wave from its left middle
            player.Draw(context, card, kRadius, media, device, s, hooks);
            context->PopLayer();
        }
        context->PopLayer();
    });
    bool scrolling = shown && !expanded && capsuleTitle.Moving();
    if (scrolling != titleTimer) {
        titleTimer = scrolling;
        if (scrolling) SetTimer(surface->Handle(), 3, 33, nullptr);
        else KillTimer(surface->Handle(), 3);
    }
}

bool NowBar::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface->Scale(), x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
    auto hit = [&]() {
        for (auto it = spots.rbegin(); it != spots.rend(); ++it)
            if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
        return 0;
    };
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_RBUTTONUP: {
        if (expanded || !openFullscreen || hit() != kCapsule) return true;
        POINT at;
        input::PointerPosition(&at);
        std::vector<GlassMenuItem> entries{GlassMenuItem{1, loc::T(L"전체화면 미디어")}, GlassMenuItem{2, loc::T(L"타이머 · 스톱워치")}};
        int choice = glass_menu::Run(entries, at);
        if (choice == 1) openFullscreen();
        else if (choice == 2 && starting) starting();
        return true;
    }
    case WM_CANCELMODE:
        rubber.Cancel();
        down = 0;
        seeking = false;
        player.CancelSeek();
        Paint();
        return true;
    case WM_LBUTTONDOWN:
        style::UsePanelMonitor(monitor ? monitor() : style::DockMonitor());
        if (expanded && player.Down(x, y, media)) {
            seeking = true;
            SetCapture(surface->Handle());
            Paint();
            return true;
        }
        down = hit();
        if (!expanded && down) {
            rubber.Down(surface->Handle(), s, Stacking());
            // side by side, the capsule is moved to another place in the row by dragging it.
            reorderDrag = !Stacking() && canDrag && canDrag() && (down == kCapsule || down >= kMiniPrevious);
            if (reorderDrag) rubber.free = true;
            SetCapture(surface->Handle());
        }
        return true;
    case WM_MOUSEMOVE:
        if (seeking) {
            player.Move(x);
            Paint();
        } else if (rubber.held) {
            if (rubber.Move() && reorderDrag && dragging) dragging(rubber.offset);
        }
        return true;
    case WM_MOUSEWHEEL:
        if (!expanded && switchTo) switchTo(GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : -1);
        return true;
    case WM_LBUTTONUP: {
        if (seeking) {
            player.Up(x, session.get());
            seeking = false;
            if (GetCapture() == surface->Handle()) ReleaseCapture();
            Paint();
            return true;
        }
        if (rubber.held && reorderDrag) {
            bool moved = rubber.dragged;
            if (moved) {
                // from where it was let go, the capsule goes to its new place.
                float offset = rubber.Keep();
                if (GetCapture() == surface->Handle()) ReleaseCapture();
                current.x += offset;
                host = Box{};
                reorderDrag = false;
                down = 0;
                if (dragged) dragged();
                Place();
                Retarget(Fit(false));
                return true;
            }
            reorderDrag = false;
        }
        if (rubber.held) {
            bool dragged = rubber.dragged;
            int direction = rubber.Up();
            if (GetCapture() == surface->Handle()) ReleaseCapture();
            if (dragged) {
                down = 0;
                if (direction && switchTo) switchTo(direction);
                Paint();
                return true;
            }
        }
        int id = hit();
        if (id && id == down) {
            if (id == kMiniPrevious || id == kMiniPlay || id == kMiniNext) {
                if (session) {
                    if (id == kMiniPrevious) session->Previous();
                    else if (id == kMiniPlay) session->PlayPause();
                    else session->Next();
                }
                Paint();
            } else if (id == kCapsule) {
                SetExpanded(true);
            } else if (id == kFold) {
                SetExpanded(false);
            } else if (id == kArt) {
                if (MediaCard::CanOpen(media)) {
                    // CollapseForLaunch: the player folds, then the app comes up.
                    std::wstring app = media.appId;
                    SetExpanded(false);
                    MediaCard::OpenApp(app);
                }
            } else if (id == kOutput) {
                SetExpanded(false);
                if (openSound) openSound();
            } else if (player.Enabled(id, media)) {
                player.Run(id, session.get());
            }
        }
        down = 0;
        return true;
    }
    case WM_TIMER:
        if (w == player.Timer()) {
            if (player.Tick(surface->Handle(), shown && expanded, media)) Paint();
            return true;
        }
        if (w == 3) {
            if (shown && !moving) Paint();
            return true;
        }
        if (w == 6) {  // a late look at the dock's room
            KillTimer(surface->Handle(), 6);
            Reload();
            return true;
        }
        if (w == 5) {  // the pause between two tracks is over, or the player is back
            KillTimer(surface->Handle(), 5);
            Refresh();
            if (shown) Paint();
            return true;
        }
        if (w == 4) {  // the round's progress ring
            if (shown && !moving && !expanded) Paint();
            return true;
        }
        return false;
    case MediaSession::kMediaMessage:
        Refresh();
        if (shown) Paint();
        return true;
    case WM_APP + 99:  // the outside press
        SetExpanded(false);
        return true;
    case AudioWatcher::kVolumeMessage:
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        if (shown) Paint();
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK NowBar::OutsideHook(int code, WPARAM w, LPARAM l) {
    // MenuDismiss: a press outside the open player folds it (CollapseOutside).
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        NowBar* bar = hooked;
        MONITORINFO info = bar->Screen();
        float s = bar->surface->Scale();
        float x = (data->pt.x - info.rcMonitor.left) / s, y = (data->pt.y - info.rcMonitor.top) / s;
        const Box& c = bar->current;
        bool inside = x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h;
        if (!inside) PostMessageW(bar->surface->Handle(), WM_APP + 99, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
