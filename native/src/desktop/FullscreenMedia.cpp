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

std::wstring Clock(double seconds) {
    int whole = int(std::max(0.0, seconds));
    wchar_t text[24];
    swprintf(text, 24, L"%d:%02d", whole / 60, whole % 60);
    return text;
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
    float s = surface->Scale();
    width = (area.right - area.left) / s;
    height = (area.bottom - area.top) / s;
    surface->SetInputArea(D2D1::RectF(0, 0, width, height));
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    clockScale = float(std::clamp(settings["FullscreenClockPercent"].Number(100), 50.0, 200.0) / 100.0);
    tiles.Load(surface->Handle());
    corners.Load(surface->Handle());
    wallpaper = Wallpaper::Read(area);
    backdrop.Reset();
    cover.Reset();
    coverOf = nullptr;
    session = std::make_unique<MediaSession>(surface->Handle());
    open = target = 1;
    speed = 0;
    probe = seeking = false;
    depart = -1;
    since = style::Fluid() && style::Animations() ? 0 : kArrive;
    Read();
    Paint();
    surface->Show();
    SetWindowPos(surface->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface->Handle());
    SetFocus(surface->Handle());
    SetTimer(surface->Handle(), kClockTimer, 500, nullptr);
    if (since < kArrive) Rise();
    Log("fullscreen-media", "open");
}

void FullscreenMedia::Rise() {
    FrameClock::Instance().Run(&since, [this](double seconds) {
        double step = std::min(seconds, .05);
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
    if (!style::Fluid() || !style::Animations()) {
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
    if (GetCapture() == surface->Handle()) ReleaseCapture();
    surface->Hide();
    tiles.Retire();
    corners.Retire();
    // The pictures are large: nothing is kept while the surface is away.
    session.reset();
    media = MediaSession::State{};
    wallpaper = Wallpaper{};
    backdrop.Reset();
    cover.Reset();
    coverOf = nullptr;
    surface->Draw([](ID2D1DeviceContext*) {});
    Log("fullscreen-media", "closed");
}

void FullscreenMedia::Probe(bool folded) {
    probe = true;
    media = MediaCard::Sample();
    open = target = folded ? 0 : 1;
    speed = 0;
    if (Visible()) Paint();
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
    target = folded ? 0 : 1;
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

void FullscreenMedia::Paint() {
    if (!surface) return;
    float p = float(std::clamp(open, 0.0, 1.0));
    spots.clear();
    bool fluid = style::Fluid();
    bool arriving = fluid && depart < 0 && since < kArrive;
    bool sheeted = fluid && (depart >= 0 || since < kArrive);
    bool morphing = fluid && open != target;
    surface->Draw([&](ID2D1DeviceContext* context) {
        D2D1_RECT_F all = D2D1::RectF(0, 0, width, height);
        fluid_look::Sheet sheet;
        Com<ID2D1PathGeometry> outline;
        if (sheeted) {
            sheet = Outline();
            outline = fluid_look::Membrane(context, sheet);
            context->Clear(D2D1::ColorF(0, 0.f));
            if (!outline) return;
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE), nullptr);
        }
        Fill(context, all, 0, D2D1::ColorF(0, 0, 0));
        if (!backdrop && wallpaper.picture)
            context->CreateBitmapFromWicBitmap(wallpaper.picture.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(backdrop.Put()));
        if (backdrop) context->DrawBitmap(backdrop.Get(), all, 1, D2D1_INTERPOLATION_MODE_LINEAR);
        if (media.cover.Get() != coverOf) {
            coverOf = media.cover.Get();
            cover.Reset();
            tone = D2D1::ColorF(24 / 255.f, 26 / 255.f, 32 / 255.f);
            if (media.cover) {
                context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(cover.Put()));
                tone = ArtworkPalette::Read(media.cover.Get()).background;
            }
        }
        // Open, the cover's tone washes over the wallpaper and a shade darkens it; folded it shows as it is.
        // Under the Fluid UI the field of colour lies over the wallpaper, tinted by the cover.
        if (fluid) fluid_look::Field(context, all, all, 0, (style::Day() ? .84f : .8f) * p);
        D2D1_COLOR_F wash = tone;
        wash.a = (fluid ? style::Day() ? .2f : .46f : .86f) * p;
        Fill(context, all, 0, wash);
        if (!fluid) Fill(context, all, 0, D2D1::ColorF(0, 0, 0, .28f * p));
        bool lightWall = GetRValue(wallpaper.average) * .299 + GetGValue(wallpaper.average) * .587 + GetBValue(wallpaper.average) * .114 > 150;
        D2D1_COLOR_F ink = p < .5f && lightWall ? D2D1::ColorF(0x10151C) : fluid && p >= .5f ? fluid_look::Ink() : White();
        // The words on the open screen and the pill.
        auto words = [&](float alpha) { return fluid ? fluid_look::Ink(alpha) : White(alpha); };
        // A piece riding up behind the sheet.
        auto ride = [&](double from, const std::function<void()>& body) {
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
        };

        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t time[8];
        swprintf(time, 8, L"%d:%02d", now.wHour % 12 == 0 ? 12 : now.wHour % 12, int(now.wMinute));
        std::wstring date = loc::Date(now, L"M월 d일 dddd");
        float foldedTop = std::max(42.f, height * .12f), size = (64 - 32 * p) * clockScale;
        float line = foldedTop + 28 + (18 - foldedTop - 28) * p;
        float day = foldedTop + (18 + 32 * clockScale * 1.15f + 6 - foldedTop) * p;
        ride(.14, [&] {
            draw::Label(context, time, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, line, width, line + size * 1.3f), ink, false);
            draw::Label(context, date, 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, day, width, day + 22), ink, false);
        });

        // The large cover between the date and the player, or the small one in the pill.
        float cardWide = std::max(240.f, std::min(640.f, width - 48)), cardHigh = std::min(216.f, std::max(180.f, height * .27f));
        float top = std::max(82.f, 18 + 32 * clockScale * 1.15f + 32);
        float edge = std::max(40.f, std::min({width - 96, height - cardHigh - 44 - top, 580.f}));
        float pillWide = std::min(kPillWidth, width - 48);
        D2D1_RECT_F pill = D2D1::RectF((width - pillWide) / 2, height - kPillHeight - 24, (width + pillWide) / 2, height - 24);
        float clockBottom = foldedTop + 28 + 64 * clockScale * 1.3f;
        tiles.Draw(context, width, clockBottom + 6, pill.top - clockBottom - 20, 1 - p,
                   TileScheme::Tinted(wallpaper.average), now, media);
        D2D1_RECT_F card = Mix(pill, D2D1::RectF((width - cardWide) / 2, height - cardHigh - 24, (width + cardWide) / 2, height - 24), p);
        D2D1_RECT_F small = D2D1::RectF(pill.left + 18, pill.top + 20, pill.left + 18 + kPillArt, pill.top + 20 + kPillArt);
        D2D1_RECT_F art = Mix(small, D2D1::RectF((width - edge) / 2, top, (width + edge) / 2, top + edge), p);
        float round = (kPillArt / 2) + (std::min(24.f, edge * .2f) - kPillArt / 2) * p;
        float cardRound = kPillHeight / 2 + (28 - kPillHeight / 2) * p;
        // The rims' colours turn while something moves and rest where they are otherwise.
        float turn = float(open * .9 + since * .8);
        if (fluid) {
            ride(.2, [&] {
                if (p < 1) Fill(context, card, cardRound, fluid_look::Pill((style::Day() ? .94f : .8f) * (1 - p)));
                if (p > 0) Fill(context, card, cardRound, fluid_look::Card((style::Day() ? .6f : .8f) * p));
                fluid_look::Rim(context, card, cardRound, 1.4f, turn, .9f);
            });
        } else if (p < 1) {
            Fill(context, card, cardRound, D2D1::ColorF(.08f, .09f, .11f, .62f * (1 - p)));
        }
        if (!media.active) {
            draw::Label(context, L"재생 중인 미디어가 없습니다", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, pill, words(1), false);
        } else {
            // Folding and opening, a thread holds the cover to the player.
            if (morphing)
                fluid_look::Thread(context, art, card, false, std::min(54.f, (art.right - art.left) * .4f) * std::sin(3.14159f * p), 1);
            ride(.2, [&] {
                if (cover)
                    draw::Cover(context, cover.Get(), art, round);
                else
                    Fill(context, art, round, D2D1::ColorF(0x3A3F4A));
                if (fluid)
                    fluid_look::Rim(context, D2D1::RectF(art.left - 3, art.top - 3, art.right + 3, art.bottom + 3), round + 3, 1.6f, turn + .35f, .9f);
            });
            spots.push_back({art, kCover});
            auto key = [&](int id, const char* glyph, D2D1_POINT_2F at, float reach, float glyphSize, float alpha, bool enabled) {
                if (alpha <= 0) return;
                D2D1_RECT_F box = D2D1::RectF(at.x - reach, at.y - reach, at.x + reach, at.y + reach);
                glyphs::Draw(context, glyph, words(alpha * (enabled ? 1.f : .35f)), at, glyphSize);
                if (enabled && alpha > .5f) spots.push_back({box, id});
            };
            // A drop of glass under a key, coming out of `from` with a thread behind it; answers where it is now.
            auto bead = [&](D2D1_POINT_2F from, D2D1_POINT_2F end, float radius, float head, float alpha) {
                float go = float(SpringPosition(head, .66));
                D2D1_POINT_2F at = D2D1::Point2F(from.x + (end.x - from.x) * go, from.y + (end.y - from.y) * go);
                float shown = alpha * Smooth(0, .25, head);
                if (!fluid || shown <= 0) return fluid ? at : end;
                float r = radius * (.45f + .55f * Smooth(0, .6, head));
                D2D1_RECT_F box = D2D1::RectF(at.x - r, at.y - r, at.x + r, at.y + r);
                if (head < 1 && std::fabs(end.x - from.x) > 1)
                    fluid_look::Thread(context, D2D1::RectF(from.x - radius, from.y - radius, from.x + radius, from.y + radius), box, true,
                                       r * 1.1f * (1 - Smooth(.35, .85, head)), shown);
                Fill(context, box, r, fluid_look::Pill(shown));
                fluid_look::Rim(context, box, r, 1.2f, turn + end.x * .003f, shown);
                return at;
            };
            const char* playing = media.playing ? "pause" : "play";
            if (p < 1) {
                // The pill: title and artist beside the cover, then play and next.
                float alpha = 1 - p, x = pill.left + 74, right = pill.right - 96;
                float middle = (pill.top + pill.bottom) / 2, shownKeys = p < .5f ? alpha : 0;
                draw::Label(context, media.title, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x, pill.top + 21, right, pill.top + 43),
                            words(alpha), false);
                draw::Label(context, media.artist, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, pill.top + 44, right, pill.top + 62),
                            words(alpha * .7f), false);
                D2D1_POINT_2F first = D2D1::Point2F(pill.right - (fluid ? 80.f : 74.f), middle), second = D2D1::Point2F(pill.right - 34, middle);
                // Next comes out of play as the screen folds.
                float head = 1 - Smooth(0, .55, p);
                bead(first, first, 18, 1, shownKeys);
                D2D1_POINT_2F moved = bead(first, second, 18, head, shownKeys);
                key(kPlay, playing, first, 20, fluid ? 20.f : 24.f, shownKeys, media.canPlay);
                key(kNext, "next", moved, 20, fluid ? 19.f : 22.f, shownKeys * (fluid ? Smooth(.4, .85, head) : 1), media.canNext);
            }
            if (p > 0) {
                float left = card.left + 12, right = card.right - 12, y = card.top + 4;
                ride(.28, [&] {
                    draw::Label(context, media.title, 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(left, y, right, y + 30), words(p), false);
                    draw::Label(context, media.artist, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left, y + 32, right, y + 52), words(p * .72f),
                                false);
                });
                float barY = card.top + 78;
                seekRect = D2D1::RectF(left, barY - 10, right, barY + 10);
                double shown = seeking ? seekShown : media.duration > 0 ? std::clamp(media.Current() / media.duration, 0.0, 1.0) : 0;
                float reached = left + float(shown) * (right - left);
                ride(.34, [&] {
                    Fill(context, D2D1::RectF(left, barY - 2, right, barY + 2), 2, words(p * (fluid ? .2f : .28f)));
                    Fill(context, D2D1::RectF(left, barY - 2, reached, barY + 2), 2, words(p));
                    // The ring marks the place in the track.
                    if (fluid)
                        fluid_look::Orb(context, D2D1::Point2F(reached, barY), 9, float(shown * 6), p);
                    else
                        Fill(context, D2D1::RectF(reached - 6, barY - 6, reached + 6, barY + 6), 6, White(p));
                    draw::Label(context, Clock(shown * media.duration), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                                D2D1::RectF(left, barY + 8, left + 80, barY + 26), words(p * .7f), false);
                    draw::Label(context, Clock(media.duration), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing,
                                D2D1::RectF(right - 80, barY + 8, right, barY + 26), words(p * .7f), false);
                });
                if (media.canSeek && p > .5f) spots.push_back({seekRect, kSeek});
                float keys = card.top + std::min(cardHigh - 34, 140.f), middle = width / 2;
                float lit = p > .5f ? p : 0;
                if (!fluid && lit > 0) Fill(context, D2D1::RectF(middle - 30, keys - 30, middle + 30, keys + 30), 30, White(p * .16f));
                D2D1_POINT_2F play = D2D1::Point2F(middle, keys), previous = D2D1::Point2F(middle - 84, keys), next = D2D1::Point2F(middle + 84, keys),
                              shuffle = D2D1::Point2F(left + 20, keys);
                // One key out of another: play first, previous and next bead off it, shuffle off previous.
                float one = arriving ? Stage(.3, .26) : 1, two = arriving ? Stage(.4, .3) : Smooth(.5, 1, p), three = arriving ? Stage(.5, .25) : Smooth(.62, 1, p);
                D2D1_POINT_2F previousAt = previous, nextAt = next, shuffleAt = shuffle;
                if (fluid) {
                    bead(play, play, 30, one, lit);
                    previousAt = bead(play, previous, 23, two, lit);
                    nextAt = bead(play, next, 23, two, lit);
                    if (media.canShuffle) shuffleAt = bead(previous, shuffle, 18, three, lit);
                }
                auto in = [&](float head) { return fluid ? Smooth(.35, .85, head) : 1.f; };
                key(kPlay, playing, play, 30, fluid ? 26.f : 30.f, lit * in(one), media.canPlay);
                key(kPrevious, "previous", previousAt, 24, fluid ? 23.f : 28.f, lit * in(two), media.canPrevious);
                key(kNext, "next", nextAt, 24, fluid ? 23.f : 28.f, lit * in(two), media.canNext);
                key(kShuffle, "shuffle", shuffleAt, 20, fluid ? 18.f : 22.f, (media.shuffling ? lit : lit * .6f) * in(three), media.canShuffle);
            }
        }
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
        corners.Draw(context, width, height, p < .001f, TileScheme::Tinted(wallpaper.average));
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
    });
}

int FullscreenMedia::Hit(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

void FullscreenMedia::Press(int id) {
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
        if (session) session->Shuffle();
        break;
    default:
        break;
    }
}

bool FullscreenMedia::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (!surface) return false;
    if (depart >= 0 && ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) || message == WM_KEYDOWN)) return true;
    if (message == WM_KEYDOWN && w == VK_ESCAPE) {
        if (!corners.Escape() && !tiles.Escape()) Leave();
        else Paint();
        return true;
    }
    if (corners.Message(message, w, l, surface->Scale()) || tiles.Message(message, w, l, surface->Scale())) return true;
    float s = surface->Scale(), x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
    auto along = [this](float at) { return std::clamp(double((at - seekRect.left) / std::max(1.f, seekRect.right - seekRect.left)), 0.0, 1.0); };
    switch (message) {
    case kQuickAction: {
        std::wstring key = pendingAction;
        const auto* spec = toggles::Find(key);
        bool command = spec && !spec->preference && key != L"theme" && key != L"awake" && key != L"startup" &&
                       key != L"mute" && key != L"efficiency" && key != L"wifi" && key != L"bluetooth" && key != L"dnd";
        if (command) Close();
        if (!probe && invokeAction) invokeAction(key);
        if (Visible()) Paint();
        return true;
    }
    case kLaunchApp: {
        StartTile app = pendingApp;
        Close();
        if (!probe) {
            if (!app.appId.empty()) MediaCard::OpenApp(app.appId);
            else shell::Open(!app.target.empty() ? app.target : app.executable);
        }
        return true;
    }
    case kTileAction:
        if (w == 20) Press(kPrevious);
        else if (w == 21) Press(kPlay);
        else if (w == 22) Press(kNext);
        else if (w == 23 || w == 30) {
            std::wstring app = media.appId;
            Close();
            if (!probe && w == 23) MediaCard::OpenApp(app);
            else if (!probe && openSearch) openSearch();
        }
        return true;
    case WidgetTile::kRefresh:
        if (Visible()) Paint();
        return true;
    case WM_LBUTTONDOWN:
        down = Hit(x, y);
        if (down == kSeek) {
            seeking = true;
            seekShown = along(x);
            SetCapture(surface->Handle());
            Paint();
        }
        return true;
    case WM_MOUSEMOVE:
        if (seeking) {
            seekShown = along(x);
            Paint();
        }
        return true;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        seeking = false;
        down = kNone;
        return true;
    case WM_LBUTTONUP:
        if (seeking) {
            seeking = false;
            ReleaseCapture();
            if (session) session->Seek(along(x));
        } else if (down != kNone && Hit(x, y) == down) {
            Press(down);
        }
        down = kNone;
        return true;
    case WM_KEYDOWN:
        // Space plays or pauses and the arrow keys skip, as in a video player.
        if (w == VK_ESCAPE) Leave();
        else if (w == VK_SPACE) Press(kPlay);
        else if (w == VK_RIGHT) Press(kNext);
        else if (w == VK_LEFT) Press(kPrevious);
        else return false;
        return true;
    case WM_TIMER:
        if (w != kClockTimer) return false;
        if (Visible() && !FrameClock::Instance().Running(this) && !FrameClock::Instance().Running(&since)) Paint();
        return true;
    case MediaSession::kMediaMessage:
        Read();
        if (Visible()) Paint();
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
