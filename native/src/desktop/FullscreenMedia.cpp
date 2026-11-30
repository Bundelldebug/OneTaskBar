#include "desktop/FullscreenMedia.h"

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
    Read();
    Paint();
    surface->Show();
    SetWindowPos(surface->Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface->Handle());
    SetFocus(surface->Handle());
    SetTimer(surface->Handle(), kClockTimer, 500, nullptr);
    Log("fullscreen-media", "open");
}

void FullscreenMedia::Close() {
    if (!Visible()) return;
    FrameClock::Instance().Stop(this);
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
    surface->Draw([&](ID2D1DeviceContext* context) {
        D2D1_RECT_F all = D2D1::RectF(0, 0, width, height);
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
        D2D1_COLOR_F wash = tone;
        wash.a = .86f * p;
        Fill(context, all, 0, wash);
        Fill(context, all, 0, D2D1::ColorF(0, 0, 0, .28f * p));
        bool lightWall = GetRValue(wallpaper.average) * .299 + GetGValue(wallpaper.average) * .587 + GetBValue(wallpaper.average) * .114 > 150;
        D2D1_COLOR_F ink = p < .5f && lightWall ? D2D1::ColorF(0x10151C) : White();

        SYSTEMTIME now{};
        GetLocalTime(&now);
        static const wchar_t* const days[] = {L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
        wchar_t time[8], date[32];
        swprintf(time, 8, L"%d:%02d", now.wHour % 12 == 0 ? 12 : now.wHour % 12, int(now.wMinute));
        swprintf(date, 32, L"%d월 %d일 %ls요일", int(now.wMonth), int(now.wDay), days[now.wDayOfWeek % 7]);
        float foldedTop = std::max(42.f, height * .12f), size = (64 - 32 * p) * clockScale;
        float line = foldedTop + 28 + (18 - foldedTop - 28) * p;
        float day = foldedTop + (18 + 32 * clockScale * 1.15f + 6 - foldedTop) * p;
        draw::Label(context, time, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, line, width, line + size * 1.3f), ink, false);
        draw::Label(context, date, 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, day, width, day + 22), ink, false);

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
        if (p < 1) Fill(context, card, kPillHeight / 2 + (28 - kPillHeight / 2) * p, D2D1::ColorF(.08f, .09f, .11f, .62f * (1 - p)));
        if (!media.active) {
            draw::Label(context, L"재생 중인 미디어가 없습니다", 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, pill, White(), false);
        } else {
            if (cover)
                draw::Cover(context, cover.Get(), art, round);
            else
                Fill(context, art, round, D2D1::ColorF(0x3A3F4A));
            spots.push_back({art, kCover});
            auto key = [&](int id, const char* glyph, D2D1_POINT_2F at, float reach, float glyphSize, float alpha, bool enabled) {
                if (alpha <= 0) return;
                D2D1_RECT_F box = D2D1::RectF(at.x - reach, at.y - reach, at.x + reach, at.y + reach);
                glyphs::Draw(context, glyph, White(alpha * (enabled ? 1.f : .35f)), at, glyphSize);
                if (enabled && alpha > .5f) spots.push_back({box, id});
            };
            const char* playing = media.playing ? "pause" : "play";
            if (p < 1) {
                // The pill: title and artist beside the cover, then play and next.
                float alpha = 1 - p, x = pill.left + 74, right = pill.right - 96;
                draw::Label(context, media.title, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(x, pill.top + 21, right, pill.top + 43),
                            White(alpha), false);
                draw::Label(context, media.artist, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, pill.top + 44, right, pill.top + 62),
                            White(alpha * .7f), false);
                float middle = (pill.top + pill.bottom) / 2;
                key(kPlay, playing, D2D1::Point2F(pill.right - 74, middle), 20, 24, p < .5f ? alpha : 0, media.canPlay);
                key(kNext, "next", D2D1::Point2F(pill.right - 34, middle), 20, 22, p < .5f ? alpha : 0, media.canNext);
            }
            if (p > 0) {
                float left = card.left + 12, right = card.right - 12, y = card.top + 4;
                draw::Label(context, media.title, 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(left, y, right, y + 30), White(p), false);
                draw::Label(context, media.artist, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left, y + 32, right, y + 52), White(p * .72f),
                            false);
                float barY = card.top + 78;
                seekRect = D2D1::RectF(left, barY - 10, right, barY + 10);
                double shown = seeking ? seekShown : media.duration > 0 ? std::clamp(media.Current() / media.duration, 0.0, 1.0) : 0;
                float reached = left + float(shown) * (right - left);
                Fill(context, D2D1::RectF(left, barY - 2, right, barY + 2), 2, White(p * .28f));
                Fill(context, D2D1::RectF(left, barY - 2, reached, barY + 2), 2, White(p));
                Fill(context, D2D1::RectF(reached - 6, barY - 6, reached + 6, barY + 6), 6, White(p));
                if (media.canSeek && p > .5f) spots.push_back({seekRect, kSeek});
                draw::Label(context, Clock(shown * media.duration), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                            D2D1::RectF(left, barY + 8, left + 80, barY + 26), White(p * .7f), false);
                draw::Label(context, Clock(media.duration), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing,
                            D2D1::RectF(right - 80, barY + 8, right, barY + 26), White(p * .7f), false);
                float keys = card.top + std::min(cardHigh - 34, 140.f), middle = width / 2;
                float lit = p > .5f ? p : 0;
                if (lit > 0) Fill(context, D2D1::RectF(middle - 30, keys - 30, middle + 30, keys + 30), 30, White(p * .16f));
                key(kPlay, playing, D2D1::Point2F(middle, keys), 30, 30, lit, media.canPlay);
                key(kPrevious, "previous", D2D1::Point2F(middle - 84, keys), 24, 28, lit, media.canPrevious);
                key(kNext, "next", D2D1::Point2F(middle + 84, keys), 24, 28, lit, media.canNext);
                key(kShuffle, "shuffle", D2D1::Point2F(left + 20, keys), 20, 22, media.shuffling ? lit : lit * .6f, media.canShuffle);
            }
        }
        D2D1_POINT_2F close = D2D1::Point2F(width - 33, 37), lock = D2D1::Point2F(width - 83, 37);
        glyphs::Draw(context, "close", ink, close, 20);
        glyphs::Draw(context, "lock", ink, lock, 20);
        spots.push_back({D2D1::RectF(close.x - 21, close.y - 21, close.x + 21, close.y + 21), kClose});
        spots.push_back({D2D1::RectF(lock.x - 21, lock.y - 21, lock.x + 21, lock.y + 21), kLock});
        corners.Draw(context, width, height, p < .001f, TileScheme::Tinted(wallpaper.average));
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
        Close();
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
    if (message == WM_KEYDOWN && w == VK_ESCAPE) {
        if (!corners.Escape() && !tiles.Escape()) Close();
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
        if (w == VK_ESCAPE) Close();
        else if (w == VK_SPACE) Press(kPlay);
        else if (w == VK_RIGHT) Press(kNext);
        else if (w == VK_LEFT) Press(kPrevious);
        else return false;
        return true;
    case WM_TIMER:
        if (w != kClockTimer) return false;
        if (Visible() && !FrameClock::Instance().Running(this)) Paint();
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
