#include "custom/Look.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "launcher/NowBar.h"
#include "ui/NowPlayerLayout.h"
#include "ui/NowPlayingFace.h"
#include "ui/Headline.h"
#include "ui/PillLook.h"
#include "ui/FileDrop.h"
#include "activity/OrielActivities.h"
#include "launcher/ActivityOrigin.h"
#include "launcher/LiveActivityLayout.h"
#include "ui/TouchInput.h"

#include "ui/GlassMenu.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "gfx/Surface.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "ui/Style.h"
#include "ui/FluidLook.h"
#include "ui/ArtworkPalette.h"
#include "ui/Loc.h"
#include "ui/Draw.h"
#include "ui/BlurIn.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

constexpr float kCompact = 44, kMargin = 12, kRadius = 22, kLeastWidth = prefs::kMediaWidth.fallback, kStatusWidth = 306;
// The classic capsule's title: its size, and where its line begins and ends in from the capsule's sides.
constexpr float kTransportSize = 11.5f, kTransportLeft = 48, kTransportRight = 14;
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
    // Oriel: files dropped on the bar are kept in the stash.
    file_drop::Accept(window, [](const std::vector<std::wstring>& paths) { activity::oriel::StashAdd(paths); });
}

HWND NowBar::Handle() const { return surface->Handle(); }
MONITORINFO NowBar::Screen() const {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
    return info;
}

NowBar::~NowBar() {
    file_drop::Forget(surface->Handle());
    outputOrigin.reset();
    WatchOrder(false);
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&sweep);
    FrameClock::Instance().Stop(&swap);
    FrameClock::Instance().Stop(&leaveTime);
    FrameClock::Instance().Stop(&waveFrames);
    FrameClock::Instance().Stop(&mediaWidth);
    FrameClock::Instance().Stop(&activity);
    frame_timer::Stop(surface->Handle(), kTitleTimer);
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

void NowBar::ReloadSoon() { SetTimer(surface->Handle(), kRoomTimer, 350, nullptr); }

void NowBar::Replace() {
    // a drag flag left over without a held press (capture lost) is dropped, so the width follows the title again.
    if (reorderDrag && !rubber.held) reorderDrag = false;
    if (shown && !expanded && !reorderDrag && !leavingMedia) Retarget(Fit(false), true);
}

// The folded capsule's words in the classic look: "title • artist" as one line.
std::wstring NowBar::TransportTitle() const {
    if (media.title.empty()) return L"미디어";
    return media.artist.empty() ? media.title : media.title + L" • " + media.artist;
}

// The width chosen in the settings, or as long as the title needs: a longer title than the longest capsule has room for
// scrolls inside it.
float NowBar::FoldedWidth() const {
    if (widthChosen) return mediaWidth;
    if (!titleMeasured || measuredTitle != media.title || measuredArtist != media.artist) {
        measuredTitle = media.title;
        measuredArtist = media.artist;
        const auto words = [](const std::wstring& text, float size) { return std::ceil(TextWidth(text, size, DWRITE_FONT_WEIGHT_SEMI_BOLD)); };
        titleNeeds = headlineStyle    ? headline::TileRight(kCompact, kStatusWidth) + 2 * headline::kTextGap + words(media.title, headline::kTextSize)
                     : referenceStyle ? now_playing::kTitleLeft + now_playing::kTitleRight + words(media.title, now_playing::kTitleSize)
                                      : kTransportLeft + kTransportRight + words(TransportTitle(), kTransportSize);
        titleMeasured = true;
    }
    return std::clamp(titleNeeds, kLeastWidth, std::max(kStatusWidth, statusWide ? statusWide() : 0.f));
}

NowBar::Box NowBar::FitPopupCover(bool& open, MONITORINFO& info, float& scale, float& screenWidth, float& zoom) const {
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
    float gap = style::DockBottomLeft() ? live_layout::CentreRoom(screenWidth) : std::max(1.f, startX - 24);
    const float wanted = FoldedWidth();
    float taken = reserve ? reserve(gap, wanted) : 0.f;
    float limit = std::max(1.f, std::min(wanted, gap - taken));
    // A long title scrolls inside. Only a lack of room makes the capsule smaller than that.
    float compact = referenceStyle ? limit : limit < 84 ? std::min(kCompact, limit) : limit;
    const float foldedHeight = kCompact;
    float popupWidth = std::max(1.f, std::min(400.f, screenWidth - 24));
    float cover=now_player::Poster(largeCover,bool(media.cover),popupWidth,cy-8-12);
    float popupHeight = cover > 0 ? cover + 178 : std::min(130.f, std::max(100.f, cy - 8 - 12));
    if (style::DockAtTop()) {
        float screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
        float below = cy + kCompact + 8, room = screenHeight - below - 12;
        cover=now_player::Poster(largeCover,bool(media.cover),popupWidth,room);
        popupHeight = cover > 0 ? cover + 178 : std::min(130.f, std::max(100.f, room));
    }
    float popupX = style::DockBottomLeft() ? live_layout::CentreLeft(screenWidth, popupWidth) : 12.f;
    if (open) return Box{popupX, std::max(12.f, cy - 8 - popupHeight), popupWidth, popupHeight};
    float compactX = kMargin;
    if (freeSpan && freeSpan(spanLeft, spanRight)) compactX = std::max(kMargin, spanLeft / zoom + 12);
    return Box{compactX, referenceStyle ? cy + kCompact - foldedHeight : cy, compact, foldedHeight};
}

NowBar::Box NowBar::FitAlone(bool open) const {
    // NowBarLayout.Fit, bottom dock: the capsule on the dock's line from 12 in, as wide as its title needs (132 at
    // least) up to 24 before the start piece and the status pill's width; the player 8 above it (below at a top dock), 400 wide, 130 high or
    // the large cover (120 to 288, by the room above) + 178.
    MONITORINFO info = Screen();
    float scale = surface->Scale();
    float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / scale;
    if (style::DockVertical()) {
        float screenHeight = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
        float wide = std::max(1.f, std::min(400.f, screenWidth - 104));
        float poster=now_player::Poster(largeCover,bool(media.cover),wide,screenHeight-24);
        float tall = poster > 0 ? poster + 178 : std::min(130.f, screenHeight - 24);
        bool left = style::dockEdge == 0;
        if (open) return Box{left ? 80.f : screenWidth - 80 - wide, 12, wide, tall};
        return Box{left ? 12.f : screenWidth - 56, 12, 44, sideCapsule ? 88.f : 44.f};
    }
    // The dock gives monitor DIPs; the bar is drawn at the dock size (NowBar.dockZoom).
    float zoom = style::DockZoom();
    return FitPopupCover(open, info, scale, screenWidth, zoom);
}

void NowBar::UpdateDeparture() {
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

void NowBar::MeasureFoldedBox() {
    // The player's large cover follows the track.
    Box opened = Fit(true);
    player.SetPoster(opened.h > 178 ? opened.h - 178 : 0);
    if (!shown) {
        // A new bar grows from a circle at its place into its capsule.
        shown = true;
        expanded = false;
        compactFade = 1;
        playerFade = 0;
        compactFrom = 1;
        playerFrom = 0;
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

void NowBar::StopBarMotion() {
    if (shown) {
        FrameClock::Instance().Stop(this);
        FrameClock::Instance().Stop(&activity);
        waveAmount = 0;
        moving = false;
        if (expanded) SetExpanded(false);
        surface->Hide();
        shown = false;
        capsuleTitle.Rest();
        frame_timer::Stop(surface->Handle(), kTitleTimer);
        titleTimer = false;
        KillTimer(surface->Handle(), kRingTimer);
        ringTimer = false;
        player.Stop(surface->Handle());
        FrameClock::Instance().Stop(this);
        moving = false;
        FrameClock::Instance().Stop(&sweep);
        FrameClock::Instance().Stop(&swap);
        swap = 1;
        FrameClock::Instance().Stop(&mediaWidth);
        // The new cover's colour is taken where the bar is placed, which it is not until it comes back: its frames would
        // wait for that for ever.
        FrameClock::Instance().Stop(&waveFrames);
        RetireReference();
    }
    if (observed) observed();
    if (mediaChanged) mediaChanged();
    if (placed) placed();
    return;
}

void NowBar::RefreshSampleMedia(auto& settings) {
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
            SetTimer(surface->Handle(), kTrackTimer, 300, nullptr);
        } else {
            heldMedia = MediaSession::State{};
        }
    }
}

void NowBar::ResolveMediaBesideTray(auto& settings, bool& wanted) {
    // Custom MediaBesideTray: only with the apps at the left, at the bottom.
    inside = insideLeft && settings["MediaBesideTray"].Bool(false) && settings["DockAlignLeft"].Bool(false) && !style::DockVertical() && !style::DockAtTop() && !style::dexStyle;
    if (inside) {
        std::wstring name = media.title.empty() ? L"미디어" : media.title;
        float natural = std::max(132.f, TextWidth(name, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64) * .76f;
        insideWidth = std::clamp(std::ceil(natural / 4) * 4, 96.f, 184.f);
    }
    if (insideChanged) insideChanged(wanted && inside ? insideWidth : 0.f);
    if (!inside && freeSpan) freeSpan(spanLeft, spanRight);
    if (spaceChanged) {
        float length = 0.f;
        if (wanted && !inside) {
            if (style::DockVertical()) length = sideCapsule ? 88.f : 44.f;
            else length = FoldedWidth();
        }
        if (style::DockBottomLeft() && enabled && !concealed) {
            const auto screen = Screen();
            const float room = live_layout::CentreRoom((screen.rcMonitor.right - screen.rcMonitor.left) / surface->Scale());
            // CentreRoom is a planning limit; reserve only the pieces actually shown.
            length = wanted ? Fit(false).w : 0.f;
            if (reserve) length += reserve(room, !wanted ? 0.f : FoldedWidth());
        }
        spaceChanged(length);
    }
}

void NowBar::NotifyMediaChange() {
    if (!leavingMedia) {
        UpdateDeparture();
    }
    if (observed) observed();
    if (mediaChanged) mediaChanged();
    return;
}

void NowBar::Refresh() {
    // ShowNowBar / NowBarLargeCover from the C# settings; the bar shows while something plays or is paused.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // The Dex bar has no room beside it; the media is in the top bar's chip.
    enabled = settings["ShowNowBar"].Bool(true) && !style::dexStyle && !style::companionBar && displayAllowed;
    headlineStyle = settings["NowBarStyle"].Number(1) == 2 && !style::DockVertical();
    referenceStyle = settings["NowBarStyle"].Number(1) == 1 && style::Glass95() && !style::DockVertical();
    largeCover = settings["NowBarLargeCover"].Bool(false);
    sideCapsule = style::DockVertical() && style::Glass95() && settings["NowBarSideCapsule"].Bool(false);
    surface->SetZoom(style::DockZoom());
    surface->UseMonitorDpi(monitor ? monitor() : style::DockMonitor());
    if (sourceBar) media = sourceBar->media;
    else if (!probe && session) media = session->Read();
    if (outputOrigin && outputOrigin->Active()) return;
    outlined = settings["NowBarOutline"].Bool(true);
    hoverOpen = settings["NowBarHoverOpen"].Bool(true);
    mediaWidth = float(prefs::kMediaWidth.Read(settings));
    widthChosen = !prefs::MediaWidthAuto(settings);
    titleMeasured = false;  // the font or the language may have changed too
    RefreshSampleMedia(settings);
    bool wanted = enabled && media.active && !concealed && !(yielded && yielded());
    ResolveMediaBesideTray(settings, wanted);

    // the media capsule leaves with a movement — it draws in to a round at its cover and the round
    // closes (Fluid: the round swells a little first); coming back meanwhile picks up from there.
    if (wanted && leavingMedia) {
        FrameClock::Instance().Stop(&leaveTime);
        leavingMedia = false;
        compactFade = 1;
        Unfade();
    }
    if (!wanted && shown && !expanded && style::Animations() && !leaveDone) {
        return NotifyMediaChange();
    }
    if (!wanted) {
        return StopBarMotion();
    }
    MeasureFoldedBox();
}

NowBar::Line NowBar::ComputeDockLine(auto& line, float& zoom, float& screenWidth) const {
    // apps at the left: the chips go in the free span between the apps and the status capsule — after the
    // media capsule when it is there, centred in the span when the media sits in the status capsule or is absent.
    // the row's room, its middle and the capsule's folded width, for the chips to lay out the row.
    line.mediaWidth = shown && !inside ? FitAlone(false).w : 0;
    const Box now = FitAlone(false);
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
    float startX = dockStart ? dockStart() / zoom : (info.rcMonitor.right - info.rcMonitor.left) / s / 2;
    line.gap = style::DockBottomLeft() ? live_layout::CentreRoom((info.rcMonitor.right - info.rcMonitor.left) / s) : std::max(1.f, startX - 24);
    line.top = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
    return ComputeDockLine(line, zoom, screenWidth);
}

bool NowBar::FlightTarget(HMONITOR on, RECT& rect) const {
    if (!shown || expanded || (outputOrigin && outputOrigin->Active())) return false;
    MONITORINFO info = Screen();
    if (on && MonitorFromRect(&info.rcMonitor, MONITOR_DEFAULTTONEAREST) != on) return false;
    // A press on the cover folds the player and opens the app at once: while folding, the place it folds to.
    const Box box = receiving ? rest : moving ? Fit(false) : current;
    float scale = surface->Scale();
    rect.left = info.rcMonitor.left + LONG(box.x * scale + .5f);
    rect.top = info.rcMonitor.top + LONG(box.y * scale + .5f);
    rect.right = rect.left + LONG(box.w * scale + .5f);
    rect.bottom = rect.top + LONG(box.h * scale + .5f);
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
        float scale = surface->Scale();
        double dx = (source.x - info.rcMonitor.left) / scale - rest.x - rest.w / 2, dy = (source.y - info.rcMonitor.top) / scale - rest.y - rest.h / 2;
        double length = std::hypot(dx, dy);
        double nudge = length > 0 ? 2 * bump / length : 0;
        current = Box{float(rest.x + (rest.w - w) / 2 + dx * nudge), float(rest.y + (rest.h - h) / 2 + dy * nudge), float(w), float(h)};
    }
    if (!shown) return;
    Place();
    Paint();
}

void NowBar::UpdateActivity() {
    const bool eligible = (sideCapsule || referenceStyle) && shown && !expanded;
    if (!eligible || !style::Animations()) {
        waveAmount = eligible && media.playing ? 1.f : 0.f;
        FrameClock::Instance().Stop(&activity);
        return;
    }
    if (!media.playing && waveAmount == 0) {
        FrameClock::Instance().Stop(&activity);
        return;
    }
    if (FrameClock::Instance().Running(&activity)) return;
    FrameClock::Instance().RunPassive(&activity, [this](double seconds) {
        seconds *= style::Pace();
        const float target = media.playing ? 1.f : 0.f;
        waveAmount += (target - waveAmount) * float(1 - std::exp(-seconds * 12));
        if (std::abs(waveAmount - target) < .002f) waveAmount = target;
        activityTime += seconds * (.15 + .85 * waveAmount);
        const bool keep = (sideCapsule || referenceStyle) && shown && !expanded && (media.playing || waveAmount > 0) && style::Animations();
        if (!keep) FrameClock::Instance().Stop(&activity);
        if (!keep || !StepSprites()) Paint();
        return keep;
    });
}

bool NowBar::RetargetExpansion(auto& spring, double& across, double& t, double& down) {
    // The Fluid UI pours: opening widens first and then rises, folding drops first and then narrows.
    if (style::FluidMotion()) {
        across = expanded ? spring(t, 30) : spring(t - .05, 30);
        down = expanded ? spring(t - .04, 28) : spring(t, 34);
    }
    if (referenceStyle) {
        across = expanded ? spring(t, 22) : spring(t - .045, 25);
        down = expanded ? spring(t - .035, 24) : spring(t, 27);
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
    const double compactTime = referenceStyle ? expanded ? since / .16 : (since - .08) / .25 : since / (expanded ? .09 : .16);
    const double playerTime = referenceStyle ? expanded ? (since - .03) / .19 : since / .15 : since / (expanded ? .21 : .09);
    compactFade = compactFrom + ((expanded ? 0.f : 1.f) - compactFrom) * float(Smooth(compactTime));
    playerFade = playerFrom + ((expanded ? 1.f : 0.f) - playerFrom) * float(Smooth(playerTime));
    Place();
    Paint();
    bool fading = since < (referenceStyle ? .5 : style::FluidMotion() ? .4 : .21);
    if (settled && !fading) {
        moving = false;
        Place();
        Paint();
        return false;
    }
    return true;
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
    if (style::Animations() && sameTarget && (moving || sameCurrent)) return;
    from = current;
    target = box;
    springTime = 0;
    if (!style::Animations()) {
        FrameClock::Instance().Stop(this);
        moving = false;
        current = target;
        compactFade = expanded ? 0.f : 1.f;
        playerFade = expanded ? 1.f : 0.f;
        Place();
        Paint();
        return;
    }
    bouncy = bounce && !expanded;
    if (moving) return;
    moving = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        // NowBar.Frame: one critically damped spring (omega 36) from where the shape was to where it should be;
        // the capsule's words fade out in 90 ms / in in 160, the player's content in in 210 / out in 90.
        springTime += seconds * style::Pace();
        auto spring = [](double time, double omega) { return time <= 0 ? 0.0 : 1 - (1 + omega * time) * std::exp(-omega * time); };
        double t = springTime, across = spring(t, kOmega), down = across;
        return RetargetExpansion(spring, across, t, down);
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
    if (!value) {
        hoverOpened = false;
        KillTimer(surface->Handle(), kRestTimer);
        KillTimer(surface->Handle(), kAwayTimer);
    }
    if (value && expanding) expanding();
    if (value && unfolding) unfolding();
    expanded = value;
    WatchOrder(value);
    if (value) KeepAbove();
    fadeAt = FrameClock::Paced();
    compactFrom = compactFade;
    playerFrom = playerFade;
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

void NowBar::ShapeGlow(D2D1_RECT_F& shape, auto& carved, ID2D1DeviceContext*& context) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(tone.r, tone.g, tone.b, 220 / 255.f)},
                                  {1.f, D2D1::ColorF(std::round(tone.r * 255 * .78f) / 255, std::round(tone.g * 255 * .78f) / 255, std::round(tone.b * 255 * .78f) / 255, 220 / 255.f)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> glass;
    collection = gradient::Stops(context, stops, 2);
    if (collection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, shape.top), D2D1::Point2F(0, shape.bottom)), collection.Get(), glass.Put());
    if (glass) {
        if (carved) context->FillGeometry(carved.Get(), glass.Get());
        else context->FillRoundedRectangle(D2D1::RoundedRect(shape, std::min(kRadius, current.h / 2), std::min(kRadius, current.h / 2)), glass.Get());
    }
    // Oriel's pill: the cover's colour glows round the edge (a dark cover's lifted towards white).
    if (pill_look::On() && !carved) {
        D2D1_COLOR_F glow = media.cover ? waveTone : D2D1::ColorF(colour::kWhite, .6f);
        const float light = glow.r * .3f + glow.g * .59f + glow.b * .11f;
        if (light < .35f) {
            const float k = (.35f - light) / .35f * .6f;
            glow = D2D1::ColorF(glow.r + (1 - glow.r) * k, glow.g + (1 - glow.g) * k, glow.b + (1 - glow.b) * k, 1);
        }
        pill_look::Halo(context, shape, std::min(kRadius, current.h / 2), glow, media.playing ? .9f : .5f);
    }
    // The Fluid rim, its colours going round as the bar opens or folds.
    else if (style::Fluid() && !carved) fluid_look::Rim(context, shape, std::min(kRadius, current.h / 2), 1.2f, current.h * .004f, .75f);
    // the same 1 px rim as the dock pieces — with DockOutline on its own,
    // and always when it sits beside the tray (the C# embedded bar always had it).
    if (outlined) {
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(style::DockDark() ? D2D1::ColorF(colour::kWhite, 0x66 / 255.f) : D2D1::ColorF(colour::kBlack, 0x48 / 255.f), line.Put());
        if (line && carved) {
            context->DrawGeometry(carved.Get(), line.Get(), 1);
        } else if (line) {
            float r = std::max(0.f, std::min(kRadius, current.h / 2) - .5f);
            context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(shape.left + .5f, shape.top + .5f, shape.right - .5f, shape.bottom - .5f), r, r), line.Get(), 1);
        }
    }
}

void NowBar::ReadCoverPalette() {
    paletteOf = media.cover.Get();
    const auto palette = ArtworkPalette::Read(media.cover.Get());
    waveTone = palette.dominant;
    D2D1_COLOR_F next = palette.background;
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

void NowBar::ApplyShapeTone(D2D1_RECT_F& shape, const float& corner) {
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
        ReadCoverPalette();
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
    sheet.corner = corner;
    sheet.at = (shape.left + shape.right) / 2;
    if (style::FluidMotion() && style::Animations() && expanded && fadeAt > 0 && !style::DockVertical() && !style::DockAtTop() && shape.bottom - shape.top > 70)
        sheet.depth = 23 * float(1 - Smooth((opening - .08) / .1));
    Com<ID2D1PathGeometry> carved;
    surface->DrawPlate([&](ID2D1DeviceContext* context) {
        if (sheet.depth > .5f) carved = fluid_look::Membrane(context, sheet);
        ShapeGlow(shape, carved, context);
    });
    if (carved) surface->SetGlassOutline(carved.Get());
}

void NowBar::Place() {
    // The window holds the capsule, the player and the shape between them; only the shape takes input.
    Box folded = Fit(false), opened = Fit(true);
    referenceWidth = folded.w;
    float left = std::min({folded.x, opened.x, current.x}), top = std::min({folded.y, opened.y, current.y});
    float right = std::max({folded.x + folded.w, opened.x + opened.w, current.x + current.w});
    float bottom = std::max({folded.y + folded.h, opened.y + opened.h, current.y + current.h});
    // Resting media redraws only the actual capsule, not an invisible expanded-player canvas at the display rate.
    if (!moving && !expanded && !receiving) {
        left = current.x;
        top = current.y;
        right = current.x + current.w;
        bottom = current.y + current.h;
    }
    MONITORINFO info = Screen();
    float scale = surface->Scale();
    Box next{std::floor(left * scale) / scale, std::floor(top * scale) / scale, 0, 0};
    next.w = std::ceil(right * scale) / scale - next.x;
    next.h = std::ceil(bottom * scale) / scale - next.y;
    // The capsule keeps its place while the window grows to hold the player, and while it shrinks again.
    const float spareX = std::max(folded.x + folded.w, opened.x + opened.w) - std::min(folded.x, opened.x) - folded.w;
    const float spareY = std::max(folded.y + folded.h, opened.y + opened.h) - std::min(folded.y, opened.y) - folded.h;
    surface->SetAnchor(spareX > 1 ? std::clamp((folded.x - std::min(folded.x, opened.x)) / spareX, 0.f, 1.f) : 0.f,
                       spareY > 1 ? std::clamp((folded.y - std::min(folded.y, opened.y)) / spareY, 0.f, 1.f) : 0.f);
    if (next.x != host.x || next.y != host.y || next.w != host.w || next.h != host.h) {
        host = next;
        surface->Place(info.rcMonitor.left + int(host.x * scale + .5f), info.rcMonitor.top + int(host.y * scale + .5f), int(host.w * scale + .5f), int(host.h * scale + .5f));
    }
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    const float corner = Corner();
    surface->SetGlassShape(shape, corner);
    ApplyShapeTone(shape, corner);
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

void NowBar::DrawFoldingShape(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context,
    D2D1_MATRIX_3X2_F& unscaled, D2D1_RECT_F& realShape, bool& shrunk) {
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
    if (shrunk) {
        context->SetTransform(unscaled);
        shape = realShape;
    }
    // A new track arrives under a light running along the capsule.
    if (sweep < 1) fluid_look::Sweep(context, shape, kRadius, sweep);
    // Folding: the ring carries the player back into the capsule and settles round the cover.
    double folding = (FrameClock::Paced() - fadeAt) * style::Pace();
    if (!referenceStyle && style::FluidMotion() && style::Animations() && !expanded && fadeAt > 0 && folding < .38) {
        const float left = shape.left + (style::DockVertical() ? 8 : 10);
        const float cy = style::DockVertical() ? shape.top + (sideCapsule ? 24 : 22) : style::DockAtTop() ? shape.top + kCompact / 2 : shape.bottom - kCompact / 2;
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
    if (!expanded) spots.push_back(Spot{style::DockVertical() ? shape : style::DockAtTop() ? D2D1::RectF(shape.left, shape.top, shape.right, shape.top + kCompact) : D2D1::RectF(shape.left, shape.bottom - kCompact, shape.right, shape.bottom), kCapsule});
    if (!expanded) spots.insert(spots.end(), miniKeys.begin(), miniKeys.end());
}

void NowBar::DrawPlaybackRing(ID2D1DeviceContext*& context, float& centerY, float& coverX) {
    double played = std::clamp(media.Current() / media.duration, 0.0, 1.0);
    D2D1_COLOR_F tone = player.Tone();
    Com<ID2D1SolidColorBrush> track, brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, .18f), track.Put());
    context->CreateSolidColorBrush(D2D1::ColorF(tone.r, tone.g, tone.b, media.playing ? 1.f : .45f), brush.Put());
    const float ring = 16.5f;
    if (track) context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(coverX, centerY), ring, ring), track.Get(), 2.2f);
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (brush && played > .001 && SUCCEEDED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) && SUCCEEDED(path->Open(sink.Put()))) {
        float k = float(std::min(played, .9995)), end = -1.5707963f + k * 6.2831853f;
        sink->BeginFigure(D2D1::Point2F(coverX, centerY - ring), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(coverX + ring * std::cos(end), centerY + ring * std::sin(end)), D2D1::SizeF(ring, ring), 0,
                                      D2D1_SWEEP_DIRECTION_CLOCKWISE, k > .5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        context->DrawGeometry(path.Get(), brush.Get(), 2.2f);
    }
}

void NowBar::DrawRoundedCover(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, ID2D1DeviceContext*& context, bool& side,
    float& centerY, float& left, bool& circle) {
    // the thumbnail is round, following the capsule's curve (as the Galaxy Now Bar).
    D2D1_RECT_F cover = D2D1::RectF(left - 2, centerY - 16, left + 30, centerY + 16);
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
    cover = D2D1::RectF(coverX - coverRadius, centerY - coverRadius, coverX + coverRadius, centerY + coverRadius);
    if (ringed) {
        DrawPlaybackRing(context, centerY, coverX);
    }
    bool wantRing = ringed && shown && !expanded && media.playing;
    if (wantRing != ringTimer) {
        ringTimer = wantRing;
        if (wantRing) SetTimer(surface->Handle(), kRingTimer, 1000, nullptr);
        else KillTimer(surface->Handle(), kRingTimer);
    }
    if (player.Cover()) {
        draw::Cover(context, player.Cover(), cover, coverRadius);
    } else {
        Com<ID2D1SolidColorBrush> face;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, .12f), face.Put());
        if (face) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(coverX, centerY), coverRadius, coverRadius), face.Get());
        glyphs::Draw(context, "volume", light, D2D1::Point2F(coverX, centerY), coverRadius);
    }
}

void NowBar::StepCoverSwap() {
    const bool first = swapped.empty();
    swapped = media.title;
    if (!first && style::Animations()) {
        swapFrom = FrameClock::PacedTicks();
        swap = 0;
        FrameClock::Instance().Run(&swap, [this](double) {
            swap = std::min(1.f, float(FrameClock::PacedTicks() - swapFrom) * float(style::Pace()) / 220.f);
            if (shown) FrameDraw(false);
            return swap < 1;
        });
    }
}

void NowBar::DrawTransportTitle(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context,
    D2D1_RECT_F& realShape, bool& shrunk, bool& side, float& centerY, float& left) {
    const std::wstring title = TransportTitle();
    // the title raised a little, and previous / play·pause / next under it.
    bool twoLine = !side && media.active;
    if (expanded) capsuleTitle.Rest();
    else if (twoLine)
        // The title and the keys under it share the room right of the cover, both centred in it.
        capsuleTitle.Draw(context, title, kTransportSize, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                          D2D1::RectF(shape.left + kTransportLeft, centerY - 19, shape.right - kTransportRight, centerY - 3), light, true);
    else capsuleTitle.Draw(context, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left + 36, centerY - 12, shape.right - 10, centerY + 12), light, false);
    if (twoLine && !expanded) {
        float k = shrunk ? current.h / kCompact : 1.f;
        auto real = [&](const D2D1_RECT_F& r) {
            return shrunk ? D2D1::RectF(realShape.left + (r.left - shape.left) * k, realShape.top + (r.top - shape.top) * k,
                                        realShape.left + (r.right - shape.left) * k, realShape.top + (r.bottom - shape.top) * k)
                          : r;
        };
        const char* marks[3] = {"previous", media.playing ? "pause" : "play", "next"};
        int ids[3] = {kMiniPrevious, kMiniPlay, kMiniNext};
        float middle = (shape.left + kTransportLeft + shape.right - kTransportRight) / 2;
        for (int i = 0; i < 3; ++i) {
            // larger keys (15 / 14), further apart, with larger presses.
            D2D1_POINT_2F at = D2D1::Point2F(middle + (i - 1) * 34.f, centerY + 9);
            if (at.x + 10 > shape.right - 8) break;
            float pressedFade = down == ids[i] ? .55f : .95f;
            glyphs::Draw(context, marks[i], D2D1::ColorF(light.r, light.g, light.b, pressedFade), at, i == 1 ? 15.f : 14.f);
            miniKeys.push_back(Spot{real(D2D1::RectF(at.x - 16, at.y - 11, at.x + 16, at.y + 12)), ids[i]});
        }
    }
}

void NowBar::DrawPageDots(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, ID2D1DeviceContext*& context) {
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

void NowBar::DrawSideShape(D2D1_RECT_F& shape, const D2D1_COLOR_F& light, auto& miniKeys, ID2D1DeviceContext*& context) {
    if (headlineStyle && !inside) {
        const float h = std::min(44.f, shape.bottom - shape.top);
        auto face = Squircle(shape, h / 2, headline::kCurve);
        Com<ID2D1SolidColorBrush> black;
        context->CreateSolidColorBrush(D2D1::ColorF(0u), black.Put());
        if (face && black) context->FillGeometry(face.Get(), black.Get());
        const float right = shape.left + headline::TileRight(h, shape.right - shape.left);
        const auto box = D2D1::RectF(shape.left + 4, shape.top + 4, right, shape.top + h - 4);
        if (right > box.left && h > 8) {
            auto mask = headline::Inner(box, 4, h / 2);
            context->PushLayer(D2D1::LayerParameters1(box, mask.Get()), nullptr);
            if (player.Cover()) draw::Cover(context, player.Cover(), box, 0);
            else glyphs::Draw(context, "music", light, D2D1::Point2F((box.left + right) / 2, shape.top + h / 2), 18);
            context->PopLayer();
        }
        if (!expanded && shape.right > right + 2 * headline::kTextGap)
            capsuleTitle.Draw(context, media.title, headline::kTextSize, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                              D2D1::RectF(right + headline::kTextGap, shape.top, shape.right - headline::kTextGap, shape.bottom), light, true);
        if (!expanded) spots.push_back({shape, kCapsule});
    } else if (referenceStyle && !inside) {
        DrawReference(context, ReferenceShape(shape), light);
    } else {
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
    DrawRoundedCover(shape, light, context, side, cy, left, circle);
    if (!circle) {
        DrawTransportTitle(shape, light, miniKeys, context, realShape, shrunk, side, cy, left);
    }
    // with the items in one bar, dots along its foot say how many and which.
    if (stackDots && !side) {
        DrawPageDots(shape, light, context);
    }
    DrawFoldingShape(shape, light, miniKeys, context, unscaled, realShape, shrunk);
    }
}

void NowBar::ApplyShapeClip(const float& swapEase, const float& compactBlur, const float& playerBlur, float& scale,
    D2D1_RECT_F& shape, std::wstring& device, const float& corner, const D2D1_COLOR_F& light, ID2D1DeviceContext*& context) {
    if (!bodyClip || clipBounds.left != shape.left || clipBounds.top != shape.top || clipBounds.right != shape.right || clipBounds.bottom != shape.bottom) {
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, corner, corner), bodyClip.Put());
        clipBounds = shape;
    }
    auto outline = headlineStyle && !inside && playerFade < 1 ? Squircle(shape, corner, headline::kCurve) : Com<ID2D1PathGeometry>{};
    ID2D1Geometry* mask = bodyClip.Get();
    if (outline) mask = outline.Get();
    context->PushLayer(D2D1::LayerParameters1(shape, mask), nullptr);
    std::vector<Spot> miniKeys;
    if (playerFade < 1) {
        // The capsule: its glow (the player surface at .2), the cover (28, radius 8; a card with the volume glyph
        // without one) in a 36 column 10 in, the title (12 semibold) centred in the rest.
        player.DrawSurface(context, shape, corner, media, .2f * .94f);
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), compactFade * (.35f + .65f * swapEase)), nullptr);
        blur_in::Draw(context, shape, compactBlur, [&](ID2D1DeviceContext* context) {
            DrawSideShape(shape, light, miniKeys, context);
        });
        context->PopLayer();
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
        if (expanded && !moving && playerFade >= 1 && playerBlur <= 0) hooks.over = surface.get();
        player.SetRippleOrigin(D2D1::Point2F(-1, -1));  // the card's wave from its left middle
        blur_in::Draw(context, card, playerBlur, [&](ID2D1DeviceContext* context) { player.Draw(context, card, kRadius, media, device, scale, hooks); });
        context->PopLayer();
    }
    if (headlineStyle && !inside) {
        // Folding, the rim runs with the shape from its first frame instead of coming with the words.
        const float back = expanded ? 0.f : float(Smooth((FrameClock::Paced() - fadeAt) * style::Pace() / .07));
        headline::Rim(context, shape, corner, player.Tone(), std::max(compactFade, back));
    }
    context->PopLayer();
}

void NowBar::DrawCurrentSurface() {
    PaintSurface(std::nullopt);
    if (capsuleTitle.Moving() && TitleRests()) {
        const bool lifted = capsuleTitle.Lifted();
        capsuleTitle.Step(*surface);
        // The title is in the window or in its picture, never in both: whichever took over, the window is drawn once more.
        if (capsuleTitle.Lifted() != lifted) {
            spots.clear();
            PaintSurface(std::nullopt);
        }
    }
    const bool scrolling = shown && !expanded && capsuleTitle.Moving() && !moving && !FrameClock::Instance().Running(&activity);
    if (scrolling != titleTimer) {
        titleTimer = scrolling;
        if (scrolling) frame_timer::Start(surface->Handle(), kTitleTimer);
        else frame_timer::Stop(surface->Handle(), kTitleTimer);
    }
}

void NowBar::PaintSurface(const std::optional<D2D1_RECT_F>& part) {
    // How blurred the folded words and the open player are while they come and go.
    const float swapEase = 1 - (1 - swap) * (1 - swap);
    const float compactBlur = (1 - compactFade) * 5 + (1 - swapEase) * 6;
    const float playerBlur = (1 - playerFade) * 7;
    float scale = surface->Scale();
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    std::wstring device = playerFade > 0 && audio ? audio->DeviceName() : L"";
    // The bar is the cover's dark glass in every colour mode, so its words and marks stay light (never the Fluid light
    // mode's dark ink).
    const float corner = Corner();
    const D2D1_COLOR_F light = D2D1::ColorF(colour::kControlWhite);
    auto draw = [&](ID2D1DeviceContext* context) {
        ApplyShapeClip(swapEase, compactBlur, playerBlur, scale, shape, device, corner, light, context);
    };
    if (part) surface->DrawPart(*part, draw);
    else surface->Draw(draw);
}

D2D1_RECT_F NowBar::ReferenceShape(const D2D1_RECT_F& shape) const {
    const float x = (shape.left + shape.right - referenceWidth) / 2;
    const float y = style::DockAtTop() ? shape.top : shape.bottom - 44;
    return D2D1::RectF(x, y, x + referenceWidth, y + 44);
}

bool NowBar::Rests() const {
    return !sideCapsule && !inside && shown && !moving && !expanded && !leavingMedia && !receiving && compactFade >= 1 && playerFade <= 0 &&
           swap >= 1 && sweep >= 1 && media.title == swapped && toneAt < 0 && paletteOf == media.cover.Get() && !player.Rippling() &&
           !(outputOrigin && outputOrigin->Active());
}

bool NowBar::Settled() const { return referenceStyle && media.playing && waveAmount >= 1 && Rests(); }

bool NowBar::TitleRests() const { return (!referenceStyle || (!media.playing && waveAmount <= 0)) && Rests(); }

void NowBar::HideSprites() {
    reelShows = false;
    reel.Hide();
    capsuleTitle.Lower();
}

bool NowBar::StepSprites() {
    if (!Settled()) {
        HideSprites();
        return false;
    }
    const auto shape = ReferenceShape(D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h));
    const bool before = reelShows, titled = capsuleTitle.Lifted(), scrolls = capsuleTitle.Moving();
    reelShows = reel.Step(*surface, shape, Corner(), waveTone, activityTime);
    if (reelShows) capsuleTitle.Step(*surface);
    // The step on which they take over draws the capsule once more, without them.
    return reelShows && before && titled == capsuleTitle.Lifted() && (capsuleTitle.Lifted() || !scrolls);
}

void NowBar::Paint() {
    if (outputOrigin && outputOrigin->Active()) return;
    if (!Settled() && (reelShows || (capsuleTitle.Lifted() && !TitleRests()))) HideSprites();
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
                    return b->shown && (b->player.Rippling() || b->toneAt >= 0);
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
    if (shown && !expanded && media.title != swapped) {
        StepCoverSwap();
    }
    DrawCurrentSurface();
}

void NowBar::ToggleSessionExpansion(int& id) {
    if (id == kMiniPrevious || id == kMiniPlay || id == kMiniNext) {
        if (session) {
            if (id == kMiniPrevious) session->Previous();
            else if (id == kMiniPlay) session->PlayPause();
            else session->Next();
        }
        Paint();
    } else if (id == kCapsule || (id == kArt && !expanded)) {
        SetExpanded(true);
    } else if (id == kFold) {
        SetExpanded(false);
    } else if (id == kArt) {
        if (MediaCard::CanOpen(media)) {
            // CollapseForLaunch: the player folds, then the app comes up.
            std::wstring app = media.appId;
            SetExpanded(false);
            if (probeOpenMedia) probeOpenMedia(app);
            else if (!probe) MediaCard::OpenApp(app);
        }
    } else if (id == kOutput) {
        if (openOutput) openOutput(OutputOrigin());
        else {
            SetExpanded(false);
            if (openSound) openSound();
        }
    } else if (player.Enabled(id, media)) {
        if (probeCommand) probeCommand(id);
        else if (!probe) player.Run(id, session.get());
    }
}

bool NowBar::TrackDragResistance(float& x) {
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
            if (direction && switchTo) switchTo(direction, rubber.DraggedHorizontal());
            Paint();
            return true;
        }
    }
    return false;
}

void NowBar::UpdateStackDrag(float& scale) {
    rubber.Down(surface->Handle(), scale, Stacking(), Stacking());
    // side by side, the capsule is moved to another place in the row by dragging it.
    reorderDrag = !Stacking() && canDrag && canDrag() && (down == kCapsule || down >= kMiniPrevious);
    if (reorderDrag) rubber.free = true;
    SetCapture(surface->Handle());
}

bool NowBar::ResolveExpandedBounds() {
    KillTimer(surface->Handle(), kRestTimer);
    POINT at;
    if (shown && !expanded && !rubber.held && input::PointerPosition(&at) && WindowFromPoint(at) == surface->Handle()) {
        SetExpanded(true);
        hoverOpened = expanded;
    }
    return true;
}

bool NowBar::ShowMediaMenu(auto& hit) {
    if (expanded || !openFullscreen || hit() != kCapsule) return true;
    POINT at;
    input::PointerPosition(&at);
    std::vector<GlassMenuItem> entries{GlassMenuItem{1, loc::T(L"전체화면 미디어")}, GlassMenuItem{2, loc::T(L"타이머 · 스톱워치")}};
    int choice = glass_menu::Run(entries, at);
    if (choice == 1) openFullscreen();
    else if (choice == 2 && starting) starting();
    return true;
}

bool NowBar::OpenOutputPicker() {
    KillTimer(surface->Handle(), kAwayTimer);
    POINT at;
    bool back = input::PointerPosition(&at) && WindowFromPoint(at) == surface->Handle();
    if (expanded && hoverOpened && !back && !seeking && !(outputOrigin && outputOrigin->Active())) SetExpanded(false);
    return true;
}

bool NowBar::UpdateBarPosition(LPARAM& lParam) {
    auto* position = reinterpret_cast<WINDOWPOS*>(lParam);
    if (shown && expanded && !concealed && position && !(position->flags & (SWP_NOZORDER | SWP_HIDEWINDOW))) {
        position->hwndInsertAfter = HWND_TOPMOST;
        position->flags |= SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    }
    return false;
}

void NowBar::BeginMediaPress(auto& hit) {
    // a press that ended any other way must not leave the capsule "being moved": Replace would never size it again.
    reorderDrag = false;
    int id = hit();
    if (id && id == down) {
        ToggleSessionExpansion(id);
    }
    down = 0;
}

std::optional<bool> NowBar::HandleWindowEvents(UINT& message, LPARAM& lParam, LRESULT& result, auto& hit) {
    switch (message) {
    case WM_WINDOWPOSCHANGING: {
        return UpdateBarPosition(lParam);
    }
    case kOrderMessage:
        orderPosted = false;
        KeepAbove();
        return true;
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_RBUTTONUP: {
        return ShowMediaMenu(hit);
    }
    case WM_CANCELMODE:
        rubber.Cancel();
        reorderDrag = false;
        down = 0;
        seeking = false;
        player.CancelSeek();
        Paint();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> NowBar::HandleMediaPress(UINT& message, float& x, float& y, float& scale, auto& hit) {
    switch (message) {
    case WM_LBUTTONDOWN:
        style::UsePanelMonitor(monitor ? monitor() : style::DockMonitor());
        if (expanded && player.Down(x, y, media)) {
            seeking = true;
            SetCapture(surface->Handle());
            Paint();
            return true;
        }
        down = hit();
        KillTimer(surface->Handle(), kRestTimer);
        // a press on the player keeps it open even after the pointer leaves.
        hoverOpened = false;
        if (!expanded && down) {
            UpdateStackDrag(scale);
        }
        return true;
    }
    return std::nullopt;
}

std::optional<bool> NowBar::HandleMediaMove(UINT& message, WPARAM& wParam, float& x, auto& hit) {
    switch (message) {
    case WM_MOUSEMOVE:
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface->Handle(), 0};
            tracking = TrackMouseEvent(&track) != FALSE;
        }
        // The video's "rest on it": a still pointer over the folded capsule opens it; back over the open player, the
        // fold that leaving started is called off.
        KillTimer(surface->Handle(), kAwayTimer);
        if (hoverOpen && !expanded && !rubber.held && !seeking && !probe && hit() != 0) SetTimer(surface->Handle(), kRestTimer, 380, nullptr);
        else KillTimer(surface->Handle(), kRestTimer);
        if (seeking) {
            player.Move(x);
            Paint();
        } else if (rubber.held) {
            if (rubber.Move() && reorderDrag && dragging) dragging(rubber.offset);
        }
        return true;
    case WM_MOUSELEAVE:
        tracking = false;
        KillTimer(surface->Handle(), kRestTimer);
        if (expanded && hoverOpened && !seeking) SetTimer(surface->Handle(), kAwayTimer, 320, nullptr);
        return true;
    case WM_MOUSEWHEEL:
        if (!expanded && switchTo) switchTo(GET_WHEEL_DELTA_WPARAM(wParam) < 0 ? 1 : -1, false);
        return true;
    }
    return std::nullopt;
}

std::optional<bool> NowBar::HandleMediaRelease(UINT& message, float& x, auto& hit) {
    switch (message) {
    case WM_LBUTTONUP: {
        if (TrackDragResistance(x)) return true;
        BeginMediaPress(hit);
        return true;
    }
    }
    return std::nullopt;
}

std::optional<bool> NowBar::HandleMediaTimer(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_TIMER:
        if (wParam == player.Timer()) {
            if (player.Tick(surface->Handle(), shown && expanded, media)) Paint();
            return true;
        }
        if (wParam == kTitleTimer) {
            if (shown && !moving) {
                // Only the picture moves; the window is drawn when the title is, or comes back, in it.
                if (capsuleTitle.Lifted() && TitleRests()) capsuleTitle.Step(*surface);
                if (!capsuleTitle.Lifted() || !TitleRests()) Paint();
            }
            return true;
        }
        if (wParam == kRestTimer) {
            return ResolveExpandedBounds();
        }
        if (wParam == kAwayTimer) {
            return OpenOutputPicker();
        }
        if (wParam == kRoomTimer) {  // a late look at the dock's room
            KillTimer(surface->Handle(), kRoomTimer);
            Reload();
            return true;
        }
        if (wParam == kTrackTimer) {  // the pause between two tracks is over, or the player is back
            KillTimer(surface->Handle(), kTrackTimer);
            Refresh();
            if (shown) Paint();
            return true;
        }
        if (wParam == kRingTimer) {  // the round's progress ring
            if (shown && !moving && !expanded) Paint();
            return true;
        }
        return false;
    }
    return std::nullopt;
}

bool NowBar::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface->Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    auto hit = [&]() {
        for (auto it = spots.rbegin(); it != spots.rend(); ++it)
            if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
        return 0;
    };
    if (auto handled = HandleWindowEvents(message, l, result, hit)) return *handled;
    if (auto handled = HandleMediaPress(message, x, y, scale, hit)) return *handled;
    if (auto handled = HandleMediaMove(message, w, x, hit)) return *handled;
    if (auto handled = HandleMediaRelease(message, x, hit)) return *handled;
    if (auto handled = HandleMediaTimer(message, w)) return *handled;
    switch (message) {
    case MediaSession::kMediaMessage:
        Refresh();
        if (widgetMediaChanged) widgetMediaChanged();
        if (shown) Paint();
        return true;
    case kOutsideMessage:  // the outside press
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
    if (code == HC_ACTION && hooked && !(hooked->outputOrigin && hooked->outputOrigin->Active()) && !hooked->probe &&
        (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        NowBar* bar = hooked;
        MONITORINFO info = bar->Screen();
        float s = bar->surface->Scale();
        float x = (data->pt.x - info.rcMonitor.left) / s, y = (data->pt.y - info.rcMonitor.top) / s;
        const Box& c = bar->current;
        bool inside = x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h;
        if (!inside) PostMessageW(bar->surface->Handle(), kOutsideMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
