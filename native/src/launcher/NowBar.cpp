#include "launcher/NowBar.h"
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
}

HWND NowBar::Handle() const { return surface->Handle(); }
MONITORINFO NowBar::Screen() const {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor ? monitor() : style::DockMonitor(), &info);
    return info;
}

NowBar::~NowBar() {
    outputOrigin.reset();
    WatchOrder(false);
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&sweep);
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

NowBar::Box NowBar::Fit(bool open) const {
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
    float startX = dockStart ? dockStart() / zoom : screenWidth / 2, cy = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
    float gap = style::DockBottomLeft() ? live_layout::CentreRoom(screenWidth) : std::max(1.f, startX - 24);
    float taken = reserve ? reserve(gap, true) : 0.f;
    float limit = std::max(1.f, std::min(referenceStyle ? 164.f : kStatusWidth, gap - taken));
    const std::wstring title = referenceStyle ? std::wstring() : media.title.empty() ? L"미디어" : media.title;
    float compact = referenceStyle ? std::min(164.f, limit) : limit < 84 ? std::min(kCompact, limit) : std::min(limit, std::max(132.f, TextWidth(title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64));
    const float foldedHeight = kCompact;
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
        if (open) return Box{12, below, popupWidth, popupHeight};
    }
    float popupX = style::DockBottomLeft() ? live_layout::CentreLeft(screenWidth, popupWidth) : 12.f;
    if (open) return Box{popupX, std::max(12.f, cy - 8 - popupHeight), popupWidth, popupHeight};
    float compactX = style::DockBottomLeft() ? live_layout::CentreLeft(screenWidth, compact + taken) : kMargin;
    return Box{compactX, referenceStyle ? cy + kCompact - foldedHeight : cy, compact, foldedHeight};
}

void NowBar::Refresh() {
    // ShowNowBar / NowBarLargeCover from the C# settings; the bar shows while something plays or is paused.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    // The Dex bar has no room beside it; the media is in the top bar's chip.
    enabled = settings["ShowNowBar"].Bool(true) && !style::dexStyle && displayAllowed;
    referenceStyle = settings["NowBarStyle"].Number(1) != 0 && style::Glass95() && !style::DockVertical();
    largeCover = settings["NowBarLargeCover"].Bool(false);
    sideCapsule = style::DockVertical() && style::Glass95() && settings["NowBarSideCapsule"].Bool(false);
    surface->SetZoom(style::DockZoom());
    surface->UseMonitorDpi(monitor ? monitor() : style::DockMonitor());
    if (sourceBar) media = sourceBar->media;
    else if (!probe && session) media = session->Read();
    if (outputOrigin && outputOrigin->Active()) return;
    bool wanted = enabled && media.active && !concealed;
    if (spaceChanged) {
        float length = wanted ? (referenceStyle ? 164.f : sideCapsule ? 88.f : 44.f) : 0.f;
        if (style::DockBottomLeft() && enabled && !concealed) {
            const auto screen = Screen();
            const float room = live_layout::CentreRoom((screen.rcMonitor.right - screen.rcMonitor.left) / surface->Scale());
            // CentreRoom is a planning limit; reserve only the pieces actually shown.
            length = wanted ? Fit(false).w : 0.f;
            if (reserve) length += reserve(room, wanted);
        }
        spaceChanged(length);
    }
    if (!wanted) {
        if (shown) {
            FrameClock::Instance().Stop(this);
            FrameClock::Instance().Stop(&activity);
            waveAmount = 0;
            moving = false;
            if (expanded) SetExpanded(false);
            surface->Hide();
            shown = false;
            capsuleTitle.Rest();
            KillTimer(surface->Handle(), 3);
            titleTimer = false;
            player.Stop(surface->Handle());
            FrameClock::Instance().Stop(this);
            moving = false;
            FrameClock::Instance().Stop(&sweep);
            RetireReference();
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
    if (style::DockVertical()) {
        float screenWidth = (info.rcMonitor.right - info.rcMonitor.left) / s;
        line.right = style::dockEdge == 0 ? 12.f : screenWidth - 56;
        line.bottom = 12 + (shown ? (sideCapsule ? 88.f : 44.f) : 0.f);
        line.gap = 1000;
        return line;
    }
    float startX = dockStart ? dockStart() / zoom : (info.rcMonitor.right - info.rcMonitor.left) / s / 2;
    line.gap = style::DockBottomLeft() ? live_layout::CentreRoom((info.rcMonitor.right - info.rcMonitor.left) / s) : std::max(1.f, startX - 24);
    line.top = std::max(kMargin, dockTop ? dockTop() / zoom : 0.f);
    if (shown) {
        Box folded = Fit(false);
        line.right = folded.x + folded.w;
    }
    return line;
}

bool NowBar::FlightTarget(HMONITOR on, RECT& rect) const {
    if (!shown || expanded || (outputOrigin && outputOrigin->Active())) return false;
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
    FrameClock::Instance().Run(&activity, [this](double seconds) {
        seconds *= style::Pace();
        const float target = media.playing ? 1.f : 0.f;
        waveAmount += (target - waveAmount) * float(1 - std::exp(-seconds * 12));
        if (std::abs(waveAmount - target) < .002f) waveAmount = target;
        activityTime += seconds * (.15 + .85 * waveAmount);
        const bool keep = (sideCapsule || referenceStyle) && shown && !expanded && (media.playing || waveAmount > 0) && style::Animations();
        if (!keep) FrameClock::Instance().Stop(&activity);
        Paint();
        return keep;
    });
}

void NowBar::Retarget(const Box& box) {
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
    if (moving) return;
    moving = true;
    FrameClock::Instance().Run(this, [this](double seconds) {
        // NowBar.Frame: one critically damped spring (omega 36) from where the shape was to where it should be;
        // the capsule's words fade out in 90 ms / in in 160, the player's content in in 210 / out in 90.
        springTime += seconds * style::Pace();
        auto spring = [](double time, double omega) { return time <= 0 ? 0.0 : 1 - (1 + omega * time) * std::exp(-omega * time); };
        double t = springTime, across = spring(t, kOmega), down = across;
        // The Fluid UI pours: opening widens first and then rises, folding drops first and then narrows.
        if (style::Fluid()) {
            across = expanded ? spring(t, 30) : spring(t - .05, 30);
            down = expanded ? spring(t - .04, 28) : spring(t, 34);
        }
        if (referenceStyle) {
            across = expanded ? spring(t, 22) : spring(t - .045, 25);
            down = expanded ? spring(t - .035, 24) : spring(t, 27);
        }
        bool settled = std::min(across, down) > .998;
        if (settled) across = down = 1;
        current = Box{float(from.x + (target.x - from.x) * across), float(from.y + (target.y - from.y) * down),
                      float(from.w + (target.w - from.w) * across), float(from.h + (target.h - from.h) * down)};
        double since = (GetTickCount64() / 1000.0 - fadeAt) * style::Pace();
        const double compactTime = referenceStyle ? expanded ? since / .16 : (since - .08) / .25 : since / (expanded ? .09 : .16);
        const double playerTime = referenceStyle ? expanded ? (since - .07) / .24 : since / .15 : since / (expanded ? .21 : .09);
        compactFade = compactFrom + ((expanded ? 0.f : 1.f) - compactFrom) * float(Smooth(compactTime));
        playerFade = playerFrom + ((expanded ? 1.f : 0.f) - playerFrom) * float(Smooth(playerTime));
        Place();
        Paint();
        bool fading = since < (referenceStyle ? .5 : style::Fluid() ? .4 : .21);
        if (settled && !fading) {
            moving = false;
            Place();
            Paint();
            return false;
        }
        return true;
    });
}

void NowBar::SetExpanded(bool value) {
    if (!shown || expanded == value) return;
    if (value && expanding) expanding();
    if (value && unfolding) unfolding();
    expanded = value;
    WatchOrder(value);
    if (value) KeepAbove();
    fadeAt = GetTickCount64() / 1000.0;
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
    float s = surface->Scale();
    Box next{std::floor(left * s) / s, std::floor(top * s) / s, 0, 0};
    next.w = std::ceil(right * s) / s - next.x;
    next.h = std::ceil(bottom * s) / s - next.y;
    if (next.x != host.x || next.y != host.y || next.w != host.w || next.h != host.h) {
        host = next;
        surface->Place(info.rcMonitor.left + int(host.x * s + .5f), info.rcMonitor.top + int(host.y * s + .5f), int(host.w * s + .5f), int(host.h * s + .5f));
    }
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    const float corner = Corner();
    surface->SetGlassShape(shape, corner);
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
        const auto palette = ArtworkPalette::Read(media.cover.Get());
        tone = palette.background;
        waveTone = palette.dominant;
        toneKnown = true;
    }
    // Fluid: while it opens, the ring that will make the player rides in a groove in the growing edge; the groove
    // closes as the ring leaves it.
    double opening = (GetTickCount64() / 1000.0 - fadeAt) * style::Pace() - .08;
    fluid_look::Sheet sheet;
    sheet.box = shape;
    sheet.corner = corner;
    sheet.at = (shape.left + shape.right) / 2;
    if (style::Fluid() && style::Animations() && expanded && fadeAt > 0 && !style::DockVertical() && !style::DockAtTop() && shape.bottom - shape.top > 70)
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
            else context->FillRoundedRectangle(D2D1::RoundedRect(shape, corner, corner), glass.Get());
        }
        // The Fluid rim, its colours going round as the bar opens or folds.
        if (style::Fluid() && !carved) fluid_look::Rim(context, shape, corner, 1.2f, current.h * .004f, .75f);
    });
    if (carved) surface->SetGlassOutline(carved.Get());
}

void NowBar::Paint() {
    if (outputOrigin && outputOrigin->Active()) return;
    spots.clear();
    if (style::Fluid() && style::Animations() && shown && !expanded && media.title != swept) {
        swept = media.title;
        sweepFrom = GetTickCount64();
        sweep = 0;
        FrameClock::Instance().Run(&sweep, [this](double) {
            sweep = std::min(1.f, float(GetTickCount64() - sweepFrom) * float(style::Pace()) / 800.f);
            if (shown) Paint();
            return sweep < 1;
        });
    }
    float s = surface->Scale();
    D2D1_RECT_F shape = D2D1::RectF(current.x - host.x, current.y - host.y, current.x - host.x + current.w, current.y - host.y + current.h);
    std::wstring device = playerFade > 0 && audio ? audio->DeviceName() : L"";
    // The bar is the cover's dark glass in every colour mode, so its words and marks stay light (never the Fluid light
    // mode's dark ink).
    const float corner = Corner();
    const D2D1_COLOR_F light = D2D1::ColorF(0xF4 / 255.f, 0xF8 / 255.f, 0xF5 / 255.f);
    surface->Draw([&](ID2D1DeviceContext* context) {
        if (!bodyClip || clipBounds.left != shape.left || clipBounds.top != shape.top || clipBounds.right != shape.right || clipBounds.bottom != shape.bottom) {
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(shape, corner, corner), bodyClip.Put());
            clipBounds = shape;
        }
        context->PushLayer(D2D1::LayerParameters1(shape, bodyClip.Get()), nullptr);
        if (playerFade < 1) {
            // The capsule: its glow (the player surface at .2), the cover (28, radius 8; a card with the volume glyph
            // without one) in a 36 column 10 in, the title (12 semibold) centred in the rest.
            player.DrawSurface(context, shape, corner, media, .2f * .94f);
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), compactFade), nullptr);
            if (referenceStyle) {
                const float x = (shape.left + shape.right - referenceWidth) / 2;
                const float y = style::DockAtTop() ? shape.top : shape.bottom - 44;
                DrawReference(context, D2D1::RectF(x, y, x + referenceWidth, y + 44), light);
            } else {
                Box folded = Fit(false);
                bool side = style::DockVertical();
                float cy = side ? shape.top + (sideCapsule ? 24 : 22) : style::DockAtTop() ? shape.top + kCompact / 2 : shape.bottom - kCompact / 2;
                float left = shape.left + (side ? 8 : 10);
                bool circle = side || folded.w < 84;
                D2D1_RECT_F cover = D2D1::RectF(left, cy - 14, left + 28, cy + 14);
                if (player.Cover()) {
                    draw::Cover(context, player.Cover(), cover, circle ? 14.f : 8.f);
                } else {
                    Com<ID2D1SolidColorBrush> face;
                    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, .12f), face.Put());
                    if (face) context->FillRoundedRectangle(D2D1::RoundedRect(cover, 8, 8), face.Get());
                    glyphs::Draw(context, "volume", light, D2D1::Point2F(left + 14, cy), 16);
                }
                if (!circle) {
                    std::wstring title = media.title.empty() ? L"미디어" : media.title;
                    if (expanded) capsuleTitle.Rest();
                    else capsuleTitle.Draw(context, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left + 36, cy - 12, shape.right - 10, cy + 12), light, false);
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
            }
            context->PopLayer();
            // A new track arrives under a light running along the capsule.
            if (sweep < 1) fluid_look::Sweep(context, shape, kRadius, sweep);
            // Folding: the ring carries the player back into the capsule and settles round the cover.
            double folding = (GetTickCount64() / 1000.0 - fadeAt) * style::Pace();
            if (!referenceStyle && style::Fluid() && style::Animations() && !expanded && fadeAt > 0 && folding < .38) {
                const float left = shape.left + (style::DockVertical() ? 8 : 10);
                const float cy = style::DockVertical() ? shape.top + (sideCapsule ? 24 : 22) : style::DockAtTop() ? shape.top + kCompact / 2 : shape.bottom - kCompact / 2;
                const bool circle = style::DockVertical() || Fit(false).w < 84;
                float k = float(Smooth((folding - .03) / .2));
                D2D1_POINT_2F middle = D2D1::Point2F((shape.left + shape.right) / 2, (shape.top + shape.bottom) / 2);
                D2D1_POINT_2F home = D2D1::Point2F(left + 14, cy);
                if (folding < .24) {
                    fluid_look::Orb(context, D2D1::Point2F(middle.x + (home.x - middle.x) * k, middle.y + (home.y - middle.y) * k), 11, float(folding) * 3);
                } else {
                    float settle = float(Smooth((folding - .24) / .14));
                    float radius = 11 + 5 * settle;
                    fluid_look::Rim(context, D2D1::RectF(home.x - radius, home.y - radius, home.x + radius, home.y + radius), circle ? radius : 9.f, 2.4f,
                                    float(folding) * 3, 1 - settle);
                }
            }
            if (!expanded && !referenceStyle) spots.push_back(Spot{style::DockVertical() ? shape : style::DockAtTop() ? D2D1::RectF(shape.left, shape.top, shape.right, shape.top + kCompact) : D2D1::RectF(shape.left, shape.bottom - kCompact, shape.right, shape.bottom), kCapsule});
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
            player.Draw(context, card, kRadius, media, device, s, hooks);
            context->PopLayer();
        }
        context->PopLayer();
    });
    bool scrolling = shown && !expanded && capsuleTitle.Moving() && !moving && !FrameClock::Instance().Running(&activity);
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
    case WM_WINDOWPOSCHANGING: {
        auto* position = reinterpret_cast<WINDOWPOS*>(l);
        if (shown && expanded && !concealed && position && !(position->flags & (SWP_NOZORDER | SWP_HIDEWINDOW))) {
            position->hwndInsertAfter = HWND_TOPMOST;
            position->flags |= SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        }
        return false;
    }
    case kOrderMessage:
        orderPosted = false;
        KeepAbove();
        return true;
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
        return true;
    case WM_MOUSEMOVE:
        if (seeking) {
            player.Move(x);
            Paint();
        }
        return true;
    case WM_LBUTTONUP: {
        if (seeking) {
            player.Up(x, session.get());
            seeking = false;
            if (GetCapture() == surface->Handle()) ReleaseCapture();
            Paint();
            return true;
        }
        int id = hit();
        if (id && id == down) {
            if (id == kCapsule || (id == kArt && !expanded)) {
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
    if (code == HC_ACTION && hooked && !(hooked->outputOrigin && hooked->outputOrigin->Active()) && !hooked->probe && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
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
