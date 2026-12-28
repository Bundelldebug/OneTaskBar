#include "desktop/FullscreenMedia.h"
#include "ui/Loc.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "launcher/QuickToggles.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/FluidLook.h"
#include "ui/Motion.h"
#include "ui/Glyphs.h"
#include "ui/MediaCard.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr UINT_PTR kClockTimer = 1;
constexpr UINT kTileAction = WM_APP + 145, kQuickAction = WM_APP + 146, kLaunchApp = WM_APP + 147;
constexpr float kPillWidth = 380, kPillHeight = 84, kPillArt = 44;
// The live activity's player in its own units (NowBar: 400 wide, the large cover 288 + 178, or 130 without a cover).
constexpr float kPlayerWidth = 400, kPlayerCover = 360, kPlayerExtra = 178, kPlayerPlain = 130, kPlayerRound = 22, kPlayerZoom = 1.8f;

D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(1, 1, 1, alpha); }

D2D1_RECT_F Mix(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float k) {
    return D2D1::RectF(a.left + (b.left - a.left) * k, a.top + (b.top - a.top) * k, a.right + (b.right - a.right) * k,
                       a.bottom + (b.bottom - a.bottom) * k);
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

float Smooth(double from, double to, double value) {
    float t = float(std::clamp((value - from) / (to - from), 0.0, 1.0));
    return t * t * (3 - 2 * t);
}

}  // namespace

FullscreenMedia::FullscreenMedia() {
    tiles.redraw = corners.redraw = [this] { if (Visible()) Paint(); };
    tiles.invoke = [this](const std::wstring& key) {
        pendingAction = key;
        PostMessageW(surface->Handle(), kQuickAction, 0, 0);
    };
    tiles.tileAction = [this](int id) { PostMessageW(surface->Handle(), kTileAction, WPARAM(id), 0); };
    corners.launch = [this](const StartTile& app) {
        pendingApp = app;
        PostMessageW(surface->Handle(), kLaunchApp, 0, 0);
    };
}

FullscreenMedia::~FullscreenMedia() { Close(); }

bool FullscreenMedia::Visible() const { return surface && surface->Visible(); }

void FullscreenMedia::PrepareMediaSurface() {
    backdrop.Reset();
    frostedBackdrop.Reset();
    cover.Reset();
    coverOf = nullptr;
    session = std::make_unique<MediaSession>(surface->Handle());
    open = target = 1;
    speed = 0;
    probe = seeking = false;
    depart = -1;
    since = style::FluidMotion() && style::Animations() ? 0 : kArrive;
    audio = std::make_unique<AudioWatcher>(surface->Handle());
    device = audio->DeviceName();
    player.ringed = true;
    player.Reset(since < kArrive ? .3 : 0);
    Read();
    if (!media.active && !hubRows.empty()) open = target = 0;
    Pace();
    Paint();
    surface->Show();
    SetWindowPos(surface->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface->Handle());
    SetFocus(surface->Handle());
    SetTimer(surface->Handle(), kClockTimer, 500, nullptr);
    if (since < kArrive) Rise();
    Log("fullscreen-media", "open");
}

void FullscreenMedia::Open(HWND over) {
    HMONITOR monitor = MonitorFromWindow(over, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return;
    if (!surface) {
        surface = std::make_unique<Surface>(L"One TaskBar · 전체화면 미디어", false);
        surface->OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    }
    const RECT& area = info.rcMonitor;
    surface->Place(area.left, area.top, area.right - area.left, area.bottom - area.top);
    float scale = surface->Scale();
    width = (area.right - area.left) / scale;
    height = (area.bottom - area.top) / scale;
    surface->SetInputArea(D2D1::RectF(0, 0, width, height));
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    hubEnabled=settings["FullscreenActivityHub"].Bool(true);
    if(hubWatching){activity::Unwatch(surface->Handle());hubWatching=false;}
    if(hubEnabled){activity::Watch(surface->Handle());hubWatching=true;RefreshHub();}
    blurWallpaper = settings["Blur"].Bool(true) && !style::Light();
    clockScale = float(std::clamp(settings["FullscreenClockPercent"].Number(100), 50.0, 200.0) / 100.0);
    tiles.Load(surface->Handle());
    corners.Load(surface->Handle());
    wallpaper = Wallpaper::Read(area);
    PrepareMediaSurface();
}

void FullscreenMedia::Rise() {
    FrameClock::Instance().Run(&since, [this](double seconds) {
        double step = std::min(seconds, .05) * style::Pace();
        if (depart >= 0) {
            depart += step;
            if (depart >= kDepart) {
                Close();
                return false;
            }
        } else {
            since = std::min(kArrive, since + step);
        }
        Paint();
        return depart >= 0 || since < kArrive;
    });
}

void FullscreenMedia::Leave() {
    if (!Visible() || depart >= 0) return;
    if (!style::FluidMotion() || !style::Animations()) {
        Close();
        return;
    }
    seeking = false;
    since = kArrive;
    depart = 0;
    Rise();
}

float FullscreenMedia::Stage(double from, double length) const {
    return float(std::clamp((since - from) / length, 0.0, 1.0));
}

fluid_look::Sheet FullscreenMedia::Outline() const {
    // Up from a drop on the bottom edge: wide first, then tall; sinking runs it backwards.
    double across, up;
    if (depart >= 0) {
        up = 1 - Smooth(0, kDepart, depart);
        across = 1 - Smooth(kDepart * .35, kDepart, depart);
    } else {
        across = SpringPosition(std::clamp(since / .42, 0.0, 1.0), .86);
        up = SpringPosition(std::clamp((since - .05) / .5, 0.0, 1.0), .9);
    }
    float wide = float(220 + (width - 220) * std::min(1.0, across)), high = float(96 + (height - 96) * std::min(1.0, up));
    fluid_look::Sheet sheet;
    sheet.box = D2D1::RectF((width - wide) / 2, height - high, (width + wide) / 2, height + 2);
    float left = 1 - float(std::clamp(up, 0.0, 1.0));
    sheet.corner = std::min(56.f, high / 2) * std::min(1.f, left * 3);
    sheet.depth = 22 * Smooth(.04, .2, up) * (1 - Smooth(.62, .9, up));
    sheet.at = width / 2;
    sheet.wide = 118;
    return sheet;
}

void FullscreenMedia::Close() {
    if (!Visible()) return;
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&since);
    depart = -1;
    since = kArrive;
    KillTimer(surface->Handle(), kClockTimer);
    KillTimer(surface->Handle(), 91);
    if(hubWatching){activity::Unwatch(surface->Handle());hubWatching=false;}
    KillTimer(surface->Handle(), 92);
    pillKey.clear();
    liveItems.clear();
    pillBounds = {};
    pillOpen = pillHeld = false;
    pillFrom = pillExpand = pillShift = 0;
    hubRows.clear();hubOffset=0;hubSelected.clear();
    if (GetCapture() == surface->Handle()) ReleaseCapture();
    player.Stop(surface->Handle());
    seeking = false;
    audio.reset();
    surface->Hide();
    tiles.Retire();
    corners.Retire();
    // The pictures are large: nothing is kept while the surface is away.
    session.reset();
    media = MediaSession::State{};
    wallpaper = Wallpaper{};
    backdrop.Reset();
    frostedBackdrop.Reset();
    cover.Reset();
    coverOf = nullptr;
    surface->Draw([](ID2D1DeviceContext*) {});
    Log("fullscreen-media", "closed");
}

void FullscreenMedia::Probe(bool folded, bool covered) {
    probe = true;
    media = MediaCard::Sample();
    if(hubEnabled) hubRows={{L"fixture:timer",L"타이머",L"03:42","timer",.62},{L"fixture:transfer",L"파일 전송",L"48%","folder",.48},{L"fixture:focus",L"집중",L"16:30","focus",.33},{L"fixture:power",L"에너지 절약 모드",L"전력 사용량을 줄이는 중","bolt"},{L"fixture:call",L"통화",L"02:15","phone"}};
    if (!covered) media.cover.Reset();
    open = target = folded ? 0 : 1;
    speed = 0;
    if (Visible()) {
        Pace();
        Paint();
    }
}

void FullscreenMedia::ProbeViewport(float wide, float tall) {
    if (!probe || !surface || !GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return;
    width = wide;
    height = tall;
    surface->Place(80, 60, int(wide * surface->Scale()), int(tall * surface->Scale()));
    Paint();
}

void FullscreenMedia::Pace() {
    if (surface) player.Update(surface->Handle(), target > .5, media);
}

void FullscreenMedia::ProbeEditing() { tiles.ProbeEdit(); }
void FullscreenMedia::ProbeAppPicker() { corners.ProbePicker(); }

void FullscreenMedia::Read() {
    if (!probe && session) media = session->Read();
}

void FullscreenMedia::Aim(bool folded) {
    if (!folded) {
        tiles.EndEdit();
        corners.Escape();
    }
    // Unfolding, the player arrives as the live activity's does.
    if (!folded && target < .5) player.Reset(.08);
    target = folded ? 0 : 1;
    Pace();
    if (!style::Animations()) {
        open = target;
        speed = 0;
        Paint();
        return;
    }
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
}

bool FullscreenMedia::Step(double seconds) {
    // A critically damped spring (C# SpringValue, omega 32): turning round mid-way keeps the speed.
    constexpr double omega = 32;
    for (double left = std::min(seconds, .1); left > 0; left -= .004) {
        double step = std::min(left, .004);
        speed += (omega * omega * (target - open) - 2 * omega * speed) * step;
        open += speed * step;
    }
    bool rest = std::fabs(target - open) < .001 && std::fabs(speed) < .02;
    if (rest) {
        open = target;
        speed = 0;
    }
    Paint();
    return !rest;
}

void FullscreenMedia::DrawZoomLayer(float& openProgress, ID2D1DeviceContext*& context, bool& poster, float& tall, float& zoom,
    D2D1_RECT_F& big, D2D1_RECT_F& card, float& cardRound, float& shownPlayer) {
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    // Cut to the card while it is still growing.
    Com<ID2D1RoundedRectangleGeometry> held;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(card, cardRound, cardRound), held.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), openProgress < 1 ? held.Get() : nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                              D2D1::IdentityMatrix(), shownPlayer),
                       nullptr);
    context->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom) * D2D1::Matrix3x2F::Translation(big.left, big.top) * before);
    auto spot = [&](int id, const D2D1_RECT_F& rect) {
        if (openProgress > .9f)
            spots.push_back({D2D1::RectF(big.left + rect.left * zoom, big.top + rect.top * zoom, big.left + rect.right * zoom,
                                         big.top + rect.bottom * zoom),
                             id});
    };
    MediaCard::Hooks hooks;
    hooks.press = [&](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
        spot(id, rect);
        body();
    };
    hooks.spot = spot;
    player.SetPoster(poster ? kPlayerCover : 0, false);
    player.Draw(context, D2D1::RectF(0, 0, kPlayerWidth, tall), kPlayerRound, media, device, surface->Scale() * zoom, hooks);
    context->SetTransform(before);
    context->PopLayer();
}

void FullscreenMedia::DrawGlassCard(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& card,
    float& cardRound, float& turn) {
    if (openProgress < 1) {
        auto fill = media.cover ? capsuleTone : fluid ? fluid_look::Pill(style::Day() ? .94f : .8f) : D2D1::ColorF(.08f, .09f, .11f, .62f);
        fill.a *= 1 - openProgress;
        Fill(context, card, cardRound, fill);
    }
    if (openProgress > 0 && openProgress < 1 && media.active) {
        // The live activity's glass: the cover's palette, darker downwards.
        D2D1_COLOR_F glassTone = media.cover ? tone : ArtworkPalette::Neutral().background;
        D2D1_GRADIENT_STOP stops[] = {
            {0.f, D2D1::ColorF(glassTone.r, glassTone.g, glassTone.b, 220 / 255.f * openProgress * (1 - openProgress))},
            {1.f, D2D1::ColorF(glassTone.r * .78f, glassTone.g * .78f, glassTone.b * .78f, 220 / 255.f * openProgress * (1 - openProgress))}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> glass;
        context->CreateGradientStopCollection(stops, 2, collection.Put());
        if (collection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, card.top), D2D1::Point2F(0, card.bottom)),
                                               collection.Get(), glass.Put());
        if (glass) context->FillRoundedRectangle(D2D1::RoundedRect(card, cardRound, cardRound), glass.Get());
    }
    if (fluid && openProgress < 1) fluid_look::Rim(context, card, cardRound, 1.4f, turn, .75f * (1 - openProgress));
}

D2D1_POINT_2F FullscreenMedia::DrawChannelFace(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, float& turn,
    D2D1_POINT_2F& from, D2D1_POINT_2F& end, float& radius, float& head, float& alpha) {
    float go = float(SpringPosition(head, .66));
    D2D1_POINT_2F at = D2D1::Point2F(from.x + (end.x - from.x) * go, from.y + (end.y - from.y) * go);
    float shown = alpha * Smooth(0, .25, head);
    if (!fluid || shown <= 0) return fluid ? at : end;
    float r = radius * (.45f + .55f * Smooth(0, .6, head));
    D2D1_RECT_F box = D2D1::RectF(at.x - r, at.y - r, at.x + r, at.y + r);
    if (head < 1 && std::fabs(end.x - from.x) > 1)
        fluid_look::Thread(context, D2D1::RectF(from.x - radius, from.y - radius, from.x + radius, from.y + radius), box, true,
                           r * 1.1f * (1 - Smooth(.35, .85, head)), shown);
    D2D1_COLOR_F face = fluid_look::Pill();
    if (media.cover) {
        const float channel = capsuleDarkInk ? 1.f : 0.f;
        const float mix = Smooth(.2, .72, openProgress);
        face = D2D1::ColorF(channel + (face.r - channel) * mix, channel + (face.g - channel) * mix,
                            channel + (face.b - channel) * mix, .16f + (face.a - .16f) * mix);
    }
    face.a *= shown;
    Fill(context, box, r, face);
    fluid_look::Rim(context, box, r, 1.2f, turn + end.x * .003f, shown);
    return at;
}

void FullscreenMedia::DrawMediaCover(ID2D1DeviceContext*& context) {
    coverOf = media.cover.Get();
    cover.Reset();
    tone = D2D1::ColorF(24 / 255.f, 26 / 255.f, 32 / 255.f);
    if (media.cover) {
        context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(cover.Put()));
        const auto palette = ArtworkPalette::Read(media.cover.Get());
        tone = palette.background;
        capsuleTone = palette.dominant;
        auto linear = [](float value) { return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f); };
        capsuleDarkInk = .2126f * linear(capsuleTone.r) + .7152f * linear(capsuleTone.g) + .0722f * linear(capsuleTone.b) > .179f;
    }
}

void FullscreenMedia::DrawPlaybackPill(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, auto& words, D2D1_RECT_F& pill,
    float& turn) {
    auto key = [&](int id, const char* glyph, D2D1_POINT_2F at, float reach, float glyphSize, float alpha, bool enabled) {
        if (alpha <= 0) return;
        D2D1_RECT_F box = D2D1::RectF(at.x - reach, at.y - reach, at.x + reach, at.y + reach);
        glyphs::Draw(context, glyph, words(alpha * (enabled ? 1.f : .35f)), at, glyphSize);
        if (enabled && alpha > .5f) spots.push_back({box, id});
    };
    // A drop of glass under a key, coming out of `from` with a thread behind it; answers where it is now.
    auto bead = [&](D2D1_POINT_2F from, D2D1_POINT_2F end, float radius, float head, float alpha) {
        return DrawChannelFace(openProgress, fluid, context, turn, from, end, radius, head, alpha);
    };
    const char* playing = media.playing ? "pause" : "play";
    if (openProgress < 1) {
        // The pill: title and artist beside the cover, then play and next.
        float alpha = 1 - openProgress, x = pill.left + 74, right = pill.right - 96;
        float middle = (pill.top + pill.bottom) / 2, shownKeys = openProgress < .5f ? alpha : 0;
        draw::Label(context, media.title, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x, pill.top + 21, right, pill.top + 43),
                    words(alpha), false);
        draw::Label(context, media.artist, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, pill.top + 44, right, pill.top + 62),
                    words(alpha * .7f), false);
        D2D1_POINT_2F first = D2D1::Point2F(pill.right - (fluid ? 80.f : 74.f), middle), second = D2D1::Point2F(pill.right - 34, middle);
        // Next comes out of play as the screen folds.
        float head = 1 - Smooth(0, .55, openProgress);
        bead(first, first, 18, 1, shownKeys);
        D2D1_POINT_2F moved = bead(first, second, 18, head, shownKeys);
        key(kPlay, playing, first, 20, fluid ? 20.f : 24.f, shownKeys, media.canPlay);
        key(kNext, "next", moved, 20, fluid ? 19.f : 22.f, shownKeys * (fluid ? Smooth(.4, .85, head) : 1), media.canNext);
    }
}

void FullscreenMedia::DrawHeaderTransition(bool& arriving, ID2D1DeviceContext*& context, double& from, auto& body) {
    float head = arriving ? Stage(from, .36) : 1;
    if (head <= 0) return;
    if (head >= 1) {
        body();
        return;
    }
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0, 46 * (1 - float(SpringPosition(head, .8)))) * before);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                              Smooth(0, .7, head)),
                       nullptr);
    body();
    context->PopLayer();
    context->SetTransform(before);
}

void FullscreenMedia::DrawCloseAndLock(float& openProgress, bool& fluid, bool& arriving, bool& sheeted, ID2D1DeviceContext*& context,
    auto& sheet, auto& outline, D2D1_COLOR_F& ink) {
    D2D1_POINT_2F close = D2D1::Point2F(width - 33, 37), lock = D2D1::Point2F(width - 83, 37);
    if (fluid) {
        // The lock key beads off the close key.
        float head = arriving ? Stage(.34, .34) : 1;
        D2D1_POINT_2F shown = D2D1::Point2F(close.x + (lock.x - close.x) * float(SpringPosition(head, .66)), lock.y);
        auto around = [](D2D1_POINT_2F at) { return D2D1::RectF(at.x - 19, at.y - 19, at.x + 19, at.y + 19); };
        if (head < 1) fluid_look::Thread(context, around(close), around(shown), true, 22 * (1 - Smooth(.35, .85, head)), 1);
        for (D2D1_POINT_2F at : {shown, close}) {
            Fill(context, around(at), 19, fluid_look::Pill(.9f));
            fluid_look::Rim(context, around(at), 19, 1.2f, at.x * .003f, .9f);
        }
        glyphs::Draw(context, "lock", fluid_look::Ink(Smooth(.3, .8, head)), shown, 17);
        glyphs::Draw(context, "close", fluid_look::Ink(), close, 17);
    } else {
        glyphs::Draw(context, "close", ink, close, 20);
        glyphs::Draw(context, "lock", ink, lock, 20);
    }
    spots.push_back({D2D1::RectF(close.x - 21, close.y - 21, close.x + 21, close.y + 21), kClose});
    spots.push_back({D2D1::RectF(lock.x - 21, lock.y - 21, lock.x + 21, lock.y + 21), kLock});
    corners.Draw(context, width, height, openProgress < .001f, TileScheme::Tinted(wallpaper.average));
    if (sheeted) {
        context->PopLayer();
        // The sheet's lit rim, and the ring riding in its groove.
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, .8f), line.Put());
        if (line) context->DrawGeometry(outline.Get(), line.Get(), 1.4f);
        float ring = sheet.depth / 22;
        if (ring > .01f)
            fluid_look::Orb(context, D2D1::Point2F(width / 2, sheet.box.top + sheet.depth - 13), 13, float(depart >= 0 ? depart * 4 : since * 2.6), ring);
    }
}

void FullscreenMedia::DrawRoundedArt(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& art, float& round,
    float& turn, float& flying) {
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), flying),
                       nullptr);
    if (cover)
        draw::Cover(context, cover.Get(), art, round);
    else
        Fill(context, art, round, D2D1::ColorF(0x3A3F4A));
    if (fluid && openProgress < 1)
        fluid_look::Rim(context, D2D1::RectF(art.left - 3, art.top - 3, art.right + 3, art.bottom + 3), round + 3, 1.6f, turn + .35f,
                        .9f * (1 - openProgress));
    context->PopLayer();
}

D2D1_COLOR_F FullscreenMedia::DrawExpandedMedia(float& openProgress, bool& fluid, float& alpha) {
    auto expanded = fluid ? fluid_look::Ink(alpha) : White(alpha);
    if (!media.cover) {
        return expanded;
    }
    const auto folded = capsuleDarkInk ? D2D1::ColorF(.035f, .035f, .035f, alpha) : White(alpha);
    const float mix = Smooth(0, .72, openProgress);
    return D2D1::ColorF(folded.r + (expanded.r - folded.r) * mix, folded.g + (expanded.g - folded.g) * mix,
                       folded.b + (expanded.b - folded.b) * mix, alpha);
}

void FullscreenMedia::DrawZoomPill(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, auto& words, auto& ride,
    bool& poster, float& tall, float& zoom, D2D1_RECT_F& big, D2D1_RECT_F& pill) {
    D2D1_RECT_F card = Mix(pill, big, openProgress);
    D2D1_RECT_F small = D2D1::RectF(pill.left + 18, pill.top + 20, pill.left + 18 + kPillArt, pill.top + 20 + kPillArt);
    // Where the player draws its cover; the pill's cover travels there.
    float inset = (kPlayerWidth - kPlayerCover) / 2;
    D2D1_RECT_F hung = D2D1::RectF(big.left + inset * zoom, big.top + 12 * zoom, big.left + (inset + kPlayerCover) * zoom, big.top + (12 + kPlayerCover) * zoom);
    D2D1_RECT_F art = Mix(small, poster ? hung : small, openProgress);
    float round = (kPillArt / 2) + (20 * zoom - kPillArt / 2) * openProgress;
    float cardRound = kPillHeight / 2 + (kPlayerRound * zoom - kPillHeight / 2) * openProgress;
    // The rims' colours turn while something moves and rest where they are otherwise.
    float turn = float(open * .9 + since * .8);
    ride(.2, [&] {
        DrawGlassCard(openProgress, fluid, context, card, cardRound, turn);
    });
    if (!media.active) {
        draw::Label(context, L"재생 중인 미디어가 없습니다", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, pill, words(1), false);
    } else {
        // The pill's cover, on its way to the player's own.
        float flying = poster ? openProgress < 1 ? 1.f : 0.f : 1 - openProgress;
        if (flying > 0) {
            ride(.2, [&] {
                DrawRoundedArt(openProgress, fluid, context, art, round, turn, flying);
            });
        }
        if (openProgress < .5f) spots.push_back({art, kCover});
        DrawPlaybackPill(openProgress, fluid, context, words, pill, turn);
        // The player itself, exactly the live activity's, in its own units.
        float shownPlayer = openProgress >= 1 ? 1.f : Smooth(.72, 1, openProgress);
        if (shownPlayer > 0) {
            ride(.28, [&] {
                DrawZoomLayer(openProgress, context, poster, tall, zoom, big, card, cardRound, shownPlayer);
            });
        }
    }
}

void FullscreenMedia::FillBackdrop(float& openProgress, bool& fluid, ID2D1DeviceContext*& context, D2D1_RECT_F& all) {
    Fill(context, all, 0, D2D1::ColorF(0, 0, 0));
    PrepareBackdrop(context);
    if (backdrop) context->DrawBitmap(backdrop.Get(), all, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    if (frostedBackdrop && openProgress > 0) context->DrawBitmap(frostedBackdrop.Get(), all, openProgress, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    if (media.cover.Get() != coverOf) {
        DrawMediaCover(context);
    }
    // Open, the cover's tone washes over the wallpaper and a shade darkens it; folded it shows as it is.
    // Under the Fluid UI the field of colour lies over the wallpaper, tinted by the cover.
    if (fluid) fluid_look::Field(context, all, all, 0, (style::Day() ? .84f : .8f) * openProgress);
    D2D1_COLOR_F wash = tone;
    wash.a = (fluid ? style::Day() ? .16f : .36f : .35f) * openProgress;
    Fill(context, all, 0, wash);
    if (!fluid) Fill(context, all, 0, D2D1::ColorF(0, 0, 0, .2f * openProgress));
}

bool FullscreenMedia::DrawSheetOutline(ID2D1DeviceContext*& context, auto& sheet, auto& outline) {
    sheet = Outline();
    outline = fluid_look::Membrane(context, sheet);
    context->Clear(D2D1::ColorF(0, 0.f));
    if (!outline) return true;
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE), nullptr);
    return false;
}

void FullscreenMedia::DrawSideArea(float& openProgress, ID2D1DeviceContext*& context, auto& ride, const bool& hub, const bool& side,
    const float& rail) {
    if(hub && openProgress>.70f) ride(.3,[&]{
        const float a=Smooth(.70,1,openProgress);
        const auto area=side ? D2D1::RectF(width-rail, std::max(90.f,(height-310.f)*.50f), width-22, std::min(height-24,std::max(90.f,(height-310.f)*.50f)+310.f))
                             : D2D1::RectF(16,height-96,width-16,height-10);
        DrawHub(context,area,side,a);
    });
}

void FullscreenMedia::DrawFoldedDate(float& openProgress, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, auto& ride, auto& time,
    std::wstring& date, bool& reference, float& foldedTop, float& size, float& line) {
    float day = foldedTop + (18 + 32 * clockScale * 1.15f + 6 - foldedTop) * openProgress;
    if (reference) {
        day = foldedTop;
        line = day + 24;
    }
    ride(.14, [&] {
        draw::Label(context, time, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, line, width, line + size * 1.3f), ink, false);
        draw::Label(context, date, 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, day, width, day + 22), ink, false);
    });
}

void FullscreenMedia::PaintMediaScene(float& openProgress, bool& fluid, bool& arriving, ID2D1DeviceContext*& context, D2D1_COLOR_F& ink,
    auto& words) {
    // A piece riding up behind the sheet.
    auto ride = [&](double from, const std::function<void()>& body) {
        DrawHeaderTransition(arriving, context, from, body);
    };

    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t time[8];
    swprintf(time, 8, L"%d:%02d", now.wHour % 12 == 0 ? 12 : now.wHour % 12, int(now.wMinute));
    std::wstring date = loc::Date(now, L"M월 d일 dddd");
    bool reference = style::Glass95();
    float foldedTop = std::max(42.f, height * .12f), size = (reference ? 64.f : 64 - 32 * openProgress) * clockScale;
    float line = foldedTop + 28 + (18 - foldedTop - 28) * openProgress;
    DrawFoldedDate(openProgress, context, ink, ride, time, date, reference, foldedTop, size, line);

    // The live activity's player, enlarged, between the date and the bottom edge; folded, the small cover's pill.
    float top = reference ? line + size * 1.3f + height * .08f : std::max(82.f, 18 + 32 * clockScale * 1.15f + 32);
    bool poster = media.cover.Get() != nullptr;
    float tall = poster ? kPlayerCover + kPlayerExtra : kPlayerPlain;
    const bool hub=hubEnabled && width>=280 && height>=345;
    const bool side=hub && width>=860 && height>=460;
    const float rail=side?std::clamp(width*.27f,240.f,336.f):0.f, footer=hub&&!side?92.f:0.f;
    const float playerWidth=width-rail, bottomSpace=height-24-float(footer*openProgress);
    float zoom = std::max(.30f, std::min({kPlayerZoom, (playerWidth - 48) / kPlayerWidth, (bottomSpace - top) / tall}));
    float bigTop = top + std::max(0.f, (bottomSpace - top - tall * zoom) / 2);
    D2D1_RECT_F big = D2D1::RectF((playerWidth - kPlayerWidth * zoom) / 2, bigTop, (playerWidth + kPlayerWidth * zoom) / 2, bigTop + tall * zoom);
    playerAt = D2D1::Point2F(big.left, big.top);
    playerZoom = zoom;
    float pillWide = std::min(kPillWidth, width - 48);
    D2D1_RECT_F pill = D2D1::RectF((width - pillWide) / 2, height - kPillHeight - 24, (width + pillWide) / 2, height - 24);
    float clockBottom = foldedTop + 28 + 64 * clockScale * 1.3f;
    tiles.Draw(context, width, clockBottom + 6, pill.top - clockBottom - 20, 1 - openProgress,
               TileScheme::Tinted(wallpaper.average), now, media);
    if (!DrawStack(context, pill, openProgress))
        DrawZoomPill(openProgress, fluid, context, words, ride, poster, tall, zoom, big, pill);
    DrawSideArea(openProgress, context, ride, hub, side, rail);
}

void FullscreenMedia::Paint() {
    if (!surface) return;
    float openProgress = float(std::clamp(open, 0.0, 1.0));
    spots.clear();
    bool fluid = style::Fluid();
    bool arriving = fluid && depart < 0 && since < kArrive;
    bool sheeted = fluid && (depart >= 0 || since < kArrive);
    surface->Draw([&](ID2D1DeviceContext* context) {
        D2D1_RECT_F all = D2D1::RectF(0, 0, width, height);
        fluid_look::Sheet sheet;
        Com<ID2D1PathGeometry> outline;
        if (sheeted) {
            if (DrawSheetOutline(context, sheet, outline)) return;
        }
        FillBackdrop(openProgress, fluid, context, all);
        bool lightWall = GetRValue(wallpaper.average) * .299 + GetGValue(wallpaper.average) * .587 + GetBValue(wallpaper.average) * .114 > 150;
        D2D1_COLOR_F ink = openProgress < .5f && lightWall ? D2D1::ColorF(0x10151C) : fluid && openProgress >= .5f ? fluid_look::Ink() : White();
        // The words on the open screen and the pill.
        auto words = [&](float alpha) -> D2D1_COLOR_F {
            return DrawExpandedMedia(openProgress, fluid, alpha);
        };
        PaintMediaScene(openProgress, fluid, arriving, context, ink, words);
        DrawCloseAndLock(openProgress, fluid, arriving, sheeted, context, sheet, outline, ink);
    });
}

int FullscreenMedia::Hit(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

void FullscreenMedia::Press(int id) {
    if (id >= 920 && id < 960) return PillPress(id);
    if(HubPress(id)) return;
    switch (id) {
    case kClose:
        Leave();
        break;
    case kLock:
        Close();
        LockWorkStation();
        break;
    case kCover:
        Aim(target > .5);
        break;
    case kPrevious:
        if (session) session->Previous();
        break;
    case kPlay:
        if (session) session->PlayPause();
        break;
    case kNext:
        if (session) session->Next();
        break;
    case kShuffle:
        if (session && media.canShuffle) session->Shuffle();
        break;
    case kRepeat:
        if (session && media.canRepeat) session->Repeat();
        break;
    case kFold:
        Aim(true);
        break;
    case kOutput:
        Close();
        if (!probe && openSound) openSound();
        break;
    default:
        break;
    }
}

void FullscreenMedia::HandleOutputDevice() {
    audio->Rebind();
    auto next=audio->DeviceName();
    if (hubEnabled && companion::OutputChanged(device,next,GetTickCount64()))RefreshHub();
    device=std::move(next);
    if (Visible()) Paint();
}

bool FullscreenMedia::HandleTileCommand() {
    std::wstring key = pendingAction;
    const auto* spec = toggles::Find(key);
    bool command = spec && !spec->preference && key != L"theme" && key != L"awake" && key != L"startup" &&
                   key != L"mute" && key != L"efficiency" && key != L"wifi" && key != L"bluetooth" && key != L"dnd";
    if (command) Close();
    if (!probe && invokeAction) invokeAction(key);
    if (Visible()) Paint();
    return true;
}

bool FullscreenMedia::HandleMediaApp() {
    StartTile app = pendingApp;
    Close();
    if (!probe) {
        if (!app.appId.empty()) MediaCard::OpenApp(app.appId);
        else shell::Open(!app.target.empty() ? app.target : app.executable);
    }
    return true;
}

bool FullscreenMedia::HandleSeekRelease() {
    seeking = true;
    down = kNone;
    SetCapture(surface->Handle());
    Paint();
    return true;
}

bool FullscreenMedia::HandleVisibleMessage(UINT& message, WPARAM& wParam) {
    if(message==activity::kChangedMessage || (message==WM_POWERBROADCAST && wParam==PBT_APMPOWERSTATUSCHANGE)){
        if(Visible() && hubEnabled && !probe){RefreshHub();Paint();} return true;
    }
    if(message==WM_TIMER && wParam==91){if(!Visible() || GetTickCount64()-hubSince>=180)KillTimer(surface->Handle(),91);if(Visible())Paint();return true;}
    if (depart >= 0 && ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_KEYDOWN)) return true;
    if (message == WM_KEYDOWN && wParam == VK_ESCAPE) {
        if (pillOpen) AnimatePill(false, 0);
        else if (!corners.Escape() && !tiles.Escape()) Leave();
        else Paint();
        return true;
    }
    return false;
}

std::optional<bool> FullscreenMedia::DispatchTileActions(UINT& message, WPARAM& wParam, float& x, float& y, float& px, float& py) {
    switch (message) {
    case kQuickAction: {
        return HandleTileCommand();
    }
    case kLaunchApp: {
        return HandleMediaApp();
    }
    case kTileAction:
        if (wParam == 20) Press(kPrevious);
        else if (wParam == 21) Press(kPlay);
        else if (wParam == 22) Press(kNext);
        else if (wParam == 23 || wParam == 30) {
            std::wstring app = media.appId;
            Close();
            if (!probe && wParam == 23) MediaCard::OpenApp(app);
            else if (!probe && openSearch) openSearch();
        }
        return true;
    case WidgetTile::kRefresh:
        if (Visible()) Paint();
        return true;
    case WM_LBUTTONDOWN:
        if (open > .9 && media.active && player.Down(px, py, media)) {
            return HandleSeekRelease();
        }
        down = Hit(x, y);
        return true;
    }
    return std::nullopt;
}

std::optional<bool> FullscreenMedia::DispatchMediaPointer(UINT& message, float& x, float& y, float& px) {
    switch (message) {
    case WM_MOUSEMOVE:
        if (seeking) {
            player.Move(px);
            Paint();
        }
        return true;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        seeking = false;
        player.CancelSeek();
        down = kNone;
        return true;
    case WM_LBUTTONUP:
        if (seeking) {
            seeking = false;
            player.Up(px, session.get());
            ReleaseCapture();
            Paint();
        } else if (down != kNone && Hit(x, y) == down) {
            Press(down);
        }
        down = kNone;
        return true;
    }
    return std::nullopt;
}

std::optional<bool> FullscreenMedia::DispatchMediaKeys(UINT& message, WPARAM& wParam) {
    switch (message) {
    case WM_KEYDOWN:
        // Space plays or pauses and the arrow keys skip, as in a video player.
        if (wParam == VK_ESCAPE) Leave();
        else if (wParam == VK_SPACE) Press(kPlay);
        else if (wParam == VK_RIGHT) Press(kNext);
        else if (wParam == VK_LEFT) Press(kPrevious);
        else return false;
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) {
            HandleOutputDevice();
        }
        return true;
    case WM_TIMER:
        if (wParam == player.Timer()) {
            if (player.Tick(surface->Handle(), Visible() && target > .5, media) && !FrameClock::Instance().Running(this) &&
                !FrameClock::Instance().Running(&since))
                Paint();
            return true;
        }
        if (wParam != kClockTimer) return false;
        if (hubEnabled && !probe && !hubRows.empty() && Visible() && GetTickCount64()-hubRefreshed>=1000) RefreshHub();
        if (Visible() && !FrameClock::Instance().Running(this) && !FrameClock::Instance().Running(&since)) Paint();
        return true;
    }
    return std::nullopt;
}

bool FullscreenMedia::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!surface) return false;
    if (message == WM_TIMER && w == 92) {
        StepPill();
        return true;
    }
    if (HandleVisibleMessage(message, w)) return true;
    if (PillInput(message, GET_X_LPARAM(l) / surface->Scale(), GET_Y_LPARAM(l) / surface->Scale())) return true;
    if (corners.Message(message, w, l, surface->Scale()) || tiles.Message(message, w, l, surface->Scale())) return true;
    float scale = surface->Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    // A point in the player's own units, for its timeline.
    float px = (x - playerAt.x) / playerZoom, py = (y - playerAt.y) / playerZoom;
    if (auto handled = DispatchTileActions(message, w, x, y, px, py)) return *handled;
    if (auto handled = DispatchMediaPointer(message, x, y, px)) return *handled;
    if (auto handled = DispatchMediaKeys(message, w)) return *handled;
    switch (message) {
    case MediaSession::kMediaMessage:
        Read();
        if (Visible()) {
            Pace();
            Paint();
        }
        return true;
    case WM_CLOSE:
        Close();
        result = 0;
        return true;
    default:
        return false;
    }
}

}  // namespace otb
