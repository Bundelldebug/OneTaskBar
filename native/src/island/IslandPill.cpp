// Oriel's pill (tryoriel.app, "Everything, in the pill"), the island's default look (IslandPill):
// - at rest the date and the time, no wider than they are;
// - whatever is happening on one line: a song with its cover, a sign-in code with its countdown, a timer with its time
//   running along the edge, a notification's sender and words; each in its own colour, glowing round the edge;
// - resting the pointer on it opens the day (the dashboard): the time, what plays, the timer, the stash, the to-dos,
//   the notifications and the week. Moving away folds it back up.
// The island stays black, as in every version; only its glow takes colour.
#include "island/Island.h"
#include "gfx/Colours.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "activity/OrielActivities.h"
#include "core/Json.h"
#include "gfx/FrameClock.h"
#include "island/IslandParts.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/GlassMenu.h"
#include "ui/LiveActivityView.h"
#include "ui/Loc.h"
#include "ui/MediaCard.h"
#include "ui/PillLook.h"
#include "ui/Style.h"

namespace otb {

using namespace island;

namespace {

constexpr UINT_PTR kHover = 11, kAway = 12, kMinute = 13;
constexpr float kPillHeight = 28, kPillMedia = 236, kPillActivity = 214, kPillNotice = 330, kDashWidth = 360, kDashRadius = 26;

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(colour::kWhite, alpha); }

float Smooth(double t) {
    float k = float(std::clamp(t, 0.0, 1.0));
    return k * k * (3 - 2 * k);
}

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Art(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius) {
    if (!bitmap) {
        Round(context, box, radius, Rgb(colour::kPillPlaceholder));
        glyphs::Draw(context, "headphones", White(.75f), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2), (box.bottom - box.top) * .55f);
        return;
    }
    draw::Cover(context, bitmap, box, radius);
}

std::wstring DateText(const SYSTEMTIME& now, const wchar_t* format) {
    wchar_t text[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, format, text, 64, nullptr);
    return text;
}

std::vector<std::wstring> Todos() {
    Json file;
    std::vector<std::wstring> items;
    if (!data::Load(L"fullscreen-todo.json", file)) return items;
    for (const auto& value : file.Items()) {
        std::wstring text = value.String();
        size_t first = text.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) continue;
        items.push_back(text.substr(first));
    }
    return items;
}

}  // namespace

std::wstring Island::PillClock() const {
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &now, nullptr, time, 32);
    // "8 화  오후 6:05", Oriel's "1 Tue 12:12 PM".
    return std::to_wstring(now.wDay) + L" " + DateText(now, L"ddd") + L"   " + time;
}

float Island::PillIdleWidth() const { return std::clamp(draw::TextWidth(PillClock(), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 30, 96.f, 220.f); }

D2D1_RECT_F Island::PillTarget(const Content& of) const {
    float width = PillIdleWidth(), height = kPillHeight;
    switch (of.kind) {
    case Kind::Idle:
        break;
    case Kind::Compact: {
        width = kPillMedia;
        if (const auto* item = Activity(of.source))
            width = item->kind == activity::Kind::LoginCode || item->kind == activity::Kind::Countdown || item->kind == activity::Kind::Timer ||
                            item->kind == activity::Kind::Stopwatch || item->kind == activity::Kind::Stash
                        ? kPillActivity
                        : kPillMedia;
        break;
    }
    case Kind::Volume:
    case Kind::Charge:
        width = kLevelWidth;
        height = kLevelHeight;
        break;
    case Kind::Card:
        width = kCardWidth;
        height = of.source == Source::Media ? kMediaCardHeight : kActivityCardHeight;
        if (const auto* item = Activity(of.source); item && activity::Live(item->kind)) height = 144;
        break;
    case Kind::Notice:
        width = kPillNotice;
        height = 34;
        break;
    case Kind::Dashboard:
        width = kDashWidth;
        height = DashboardHeight();
        break;
    }
    float left = (kHostWidth - width) / 2;
    const bool line = of.kind == Kind::Idle || of.kind == Kind::Compact || of.kind == Kind::Notice;
    const float top = line ? std::max(1.f, (SafeAreaHeight() - height) / 2) : kTopInset + 2;
    return D2D1::RectF(left, top, left + width, top + height);
}

D2D1_COLOR_F Island::PillColour(const Content& of) {
    switch (of.kind) {
    case Kind::Idle:
        return White(.55f);
    case Kind::Volume:
        return White(.6f);
    case Kind::Charge:
        return Rgb(colour::kGreen);
    case Kind::Notice:
        return Rgb(colour::kBudsBlue);
    case Kind::Dashboard:
        return White(.35f);
    default:
        break;
    }
    if (of.source == Source::Media) {
        ReadTone();
        D2D1_COLOR_F colour = rim;
        // a dark cover still glows: its colour is lifted towards white.
        float light = colour.r * .3f + colour.g * .59f + colour.b * .11f;
        if (light < .35f) {
            float k = (.35f - light) / .35f * .6f;
            colour = D2D1::ColorF(colour.r + (1 - colour.r) * k, colour.g + (1 - colour.g) * k, colour.b + (1 - colour.b) * k);
        }
        colour.a = 1;
        return media.cover ? colour : White(.6f);
    }
    if (const auto* item = Activity(of.source)) {
        if (item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch) return Rgb(colour::kOrange);
        if (item->kind == activity::Kind::Recording) return Rgb(colour::kDeepRed);
        D2D1_COLOR_F colour = Rgb(item->notice ? item->accent : live_view::Accent(*item));
        if (colour.r + colour.g + colour.b < .35f) colour = Rgb(colour::kQuietAccent);
        return colour;
    }
    return White(.5f);
}

void Island::ArmMinute() {
    if (!pilled) {
        KillTimer(surface.Handle(), kMinute);
        return;
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    UINT next = UINT((60 - now.wSecond) * 1000 - now.wMilliseconds + 50);
    SetTimer(surface.Handle(), kMinute, std::max(200u, next), nullptr);
}

void Island::DrawPillContent(ID2D1DeviceContext*& context, float& radius) {
    float shown = Smooth((contentAge - .08) / .22);
    if (shown <= 0) return;
    Com<ID2D1RoundedRectangleGeometry> clip;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(current, radius, radius), clip.Put());
    const D2D1_RECT_F box = to;
    Soft(context, (1 - shown) * 5, shown, clip.Get(), [&] {
        switch (content.kind) {
        case Kind::Idle:
            draw::Label(context, PillClock(), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, box, White(.95f), false);
            break;
        case Kind::Compact:
            PillCompact(context, box);
            break;
        case Kind::Volume:
        case Kind::Charge:
            DrawLevel(context, box);
            break;
        case Kind::Card:
            if (content.source == Source::Media) DrawMediaCard(context, box);
            else DrawActivityCard(context, box);
            break;
        case Kind::Notice:
            PillNotice(context, box);
            break;
        case Kind::Dashboard:
            DrawDashboard(context, box);
            break;
        }
    });
}

void Island::RenderPill(ID2D1DeviceContext* context) {
    const float height = current.bottom - current.top;
    float radius = content.kind == Kind::Card ? kCardRadius : content.kind == Kind::Dashboard ? kDashRadius : height / 2;
    radius = std::min(radius, height / 2);
    // The neighbours: small black circles beside the pill, each with its colour.
    if (content.kind == Kind::Compact) {
        float grown = Smooth(neighbourAge / .3);
        for (size_t i = 0; i < neighbours.size(); ++i) {
            D2D1_RECT_F circle = Satellite(current, i, grown);
            float half = (circle.right - circle.left) / 2;
            Round(context, circle, half, Rgb(colour::kIslandPill));
            pill_look::Halo(context, circle, half, PillColour(Content{Kind::Compact, 0, false, neighbours[i]}), .7f * grown);
            DrawSatellite(context, circle, neighbours[i], Smooth((neighbourAge - .12) / .22));
        }
    }
    Round(context, current, radius, Rgb(colour::kIslandPill));
    // The glow moves to the new colour with the shape.
    D2D1_COLOR_F glow = PillColour(content);
    if (contentAge < .3 && before.kind != content.kind) {
        D2D1_COLOR_F old = PillColour(before);
        float k = Smooth(contentAge / .3);
        glow = D2D1::ColorF(old.r + (glow.r - old.r) * k, old.g + (glow.g - old.g) * k, old.b + (glow.b - old.b) * k, old.a + (glow.a - old.a) * k);
    }
    const bool resting = content.kind == Kind::Idle || content.kind == Kind::Dashboard;
    pill_look::Halo(context, current, radius, glow, resting ? .55f : 1.f);
    // What has passed of a countdown runs along the edge.
    if (content.kind == Kind::Compact) {
        if (const auto* item = Activity(content.source)) {
            double progress = item->progress;
            if (item->kind == activity::Kind::Timer && item->total > 0) progress = 1 - item->seconds / item->total;
            if (progress >= 0 && item->kind != activity::Kind::LoginCode) pill_look::EdgeProgress(context, current, radius, progress, glow, 2.2f);
        }
    }
    return DrawPillContent(context, radius);
}

void Island::DrawCompactItem(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, const float& middle, auto& item) {
    const D2D1_COLOR_F colour = PillColour(content);
    const D2D1_RECT_F icon = D2D1::RectF(box.left + 6, middle - 9, box.left + 24, middle + 9);
    if (item->kind == activity::Kind::LoginCode) {
        // Oriel: the key, the code spaced out, the countdown ring; a press copies it.
        Round(context, icon, 9, D2D1::ColorF(colour.r, colour.g, colour.b, .25f));
        glyphs::Draw(context, "lock", colour, D2D1::Point2F(icon.left + 9, middle), 11);
        std::wstring spaced;
        for (wchar_t c : item->title) {
            if (!spaced.empty()) spaced += L'\x2009';
            spaced += c;
        }
        const bool copied = !item->running;
        draw::Label(context, copied ? loc::T(L"복사됨") : spaced, copied ? 12.f : 14.f, DWRITE_FONT_WEIGHT_BOLD, Align::Center,
                    D2D1::RectF(box.left + 28, box.top, box.right - 28, box.bottom), White(), false);
        pill_look::Countdown(context, D2D1::Point2F(box.right - 15, middle), 6.5f, item->total > 0 ? item->seconds / item->total : 0, colour);
        return;
    }
    if (item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch || item->kind == activity::Kind::Recording) {
        glyphs::Draw(context, activity::Glyph(item->kind), colour, D2D1::Point2F(icon.left + 9, middle), 13);
    } else {
        live_view::Icon(context, *item, icon);
    }
    const std::wstring title = item->kind == activity::Kind::Timer || item->kind == activity::Kind::Stopwatch || item->kind == activity::Kind::Recording
                                   ? (item->label.empty() ? activity::Title(item->kind) : item->label)
                                   : live_view::Title(*item);
    std::wstring value = live_view::CompactText(*item);
    if (value == title) value.clear();
    const float valueWidth = value.empty() ? 0 : std::min(96.f, draw::TextWidth(value, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 4);
    draw::Label(context, loc::T(title), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 30, box.top, box.right - 12 - valueWidth - 6, box.bottom), White(item->running || item->notice ? .96f : .7f), false);
    if (!value.empty()) {
        D2D1_COLOR_F ink = colour;
        if (!item->running && !item->notice) ink.a = .6f;
        draw::Label(context, loc::T(value), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing, D2D1::RectF(box.right - 12 - valueWidth, box.top, box.right - 12, box.bottom),
                    ink, false);
    }
}

void Island::PillCompact(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    const float middle = (box.top + box.bottom) / 2;
    if (content.source == Source::Media) {
        Art(context, Island::Cover(context), D2D1::RectF(box.left + 5, middle - 9, box.left + 23, middle + 9), 5);
        std::wstring title = media.title.empty() ? media.artist : media.title;
        Scroll(context, pillTitle, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(box.left + 31, box.top, box.right - 36, box.bottom), White(.96f), false);
        DrawBars(context, D2D1::Point2F(box.right - 20, middle), 12, PillColour(content));
        return;
    }
    const activity::Item* item = Activity(content.source);
    if (!item) return;
    return DrawCompactItem(context, box, middle, item);
}

void Island::PillNotice(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    // Oriel: the bell (or the app's own icon), who it is from, and the words on one line.
    const float middle = (box.top + box.bottom) / 2;
    const D2D1_RECT_F icon = D2D1::RectF(box.left + 8, middle - 10, box.left + 28, middle + 10);
    Com<ID2D1Bitmap> logo;
    if (notice.logo) context->CreateBitmapFromWicBitmap(notice.logo.Get(), nullptr, logo.Put());
    if (logo) context->DrawBitmap(logo.Get(), icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    else glyphs::Draw(context, "notification", White(.9f), D2D1::Point2F(icon.left + 10, middle), 14);
    const std::wstring who = notice.title.empty() ? notice.app : notice.title;
    const float whoWidth = std::min(120.f, draw::TextWidth(who, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 2);
    draw::Label(context, who, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(icon.right + 8, box.top, icon.right + 8 + whoWidth, box.bottom),
                White(), false);
    std::wstring words = notice.body;
    std::replace(words.begin(), words.end(), L'\n', L' ');
    draw::Label(context, words, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(icon.right + 16 + whoWidth, box.top, box.right - 14, box.bottom),
                White(.66f), false);
}

float Island::DashboardHeight() const {
    // the header, what plays, two rows of tiles, the week, and the margins.
    float height = 14 + 46 + 10 + (58 * 2 + 8) + 10 + 56 + 14;
    if (media.active) height += 60 + 8;
    return height;
}

void Island::DrawDashboardNotes(float& y, const float& gap, auto& tile) {
    // The timer: the Clock app's, or the one started here; else a press starts one.
    std::wstring timerLine = loc::T(L"눌러서 시작");
    D2D1_COLOR_F timerColour = Rgb(colour::kOrange);
    for (const auto& item : activities) {
        if (item.kind == activity::Kind::Countdown || item.kind == activity::Kind::Timer) {
            timerLine = live_view::CompactText(item) + (item.running ? L"" : L"  ·  " + loc::T(L"일시 정지"));
            if (item.kind == activity::Kind::Countdown) timerColour = Rgb(item.accent);
            break;
        }
    }
    tile(0, 0, "timer", timerColour, loc::T(L"타이머"), timerLine, kDashTimer);
    const auto stash = activity::oriel::Stash();
    std::wstring stashLine = stash.empty() ? loc::T(L"파일을 알약에 끌어 놓기") : L"";
    if (!stash.empty()) {
        std::wstring leaf = stash.back();
        size_t slash = leaf.find_last_of(L"\\/");
        if (slash != std::wstring::npos) leaf = leaf.substr(slash + 1);
        stashLine = std::to_wstring(stash.size()) + loc::T(L"개") + L" · " + leaf;
    }
    tile(1, 0, "folder", Rgb(colour::kBlue), loc::T(L"보관함"), stashLine, kDashStash);
    const auto todos = Todos();
    tile(0, 1, "edit", Rgb(colour::kGreen), loc::T(L"할 일"), todos.empty() ? loc::T(L"모두 끝냈어요") : std::to_wstring(todos.size()) + L" · " + todos.front(),
         kDashTodo);
    std::vector<NotificationFeed::Item> notes;
    if (recentNotices) notes = recentNotices();
    std::wstring noteLine = loc::T(L"새 알림 없음");
    if (!notes.empty()) noteLine = (notes.front().app.empty() ? notes.front().title : notes.front().app) + L": " + notes.front().title;
    tile(1, 1, "notification", Rgb(colour::kDeepRed), loc::T(L"알림") + (notes.empty() ? L"" : L"  " + std::to_wstring(notes.size())), noteLine, kDashNotices);
    y += 58 * 2 + gap + 10;
}

void Island::DrawDashboardDate(ID2D1DeviceContext*& context, const float& left, const float& right, float& y,
    SYSTEMTIME& now) {
    // The greeting, the day, and the time.
    const wchar_t* greeting = now.wHour < 5 ? L"좋은 밤이에요" : now.wHour < 12 ? L"좋은 아침이에요" : now.wHour < 18 ? L"좋은 오후예요" : L"좋은 저녁이에요";
    draw::Label(context, loc::T(greeting), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y, right - 110, y + 18), White(.6f), false);
    draw::Label(context, DateText(now, L"MMMM d dddd"), 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, y + 18, right - 110, y + 44),
                White(), false);
    wchar_t time[32] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS | TIME_NOTIMEMARKER | TIME_FORCE24HOURFORMAT, &now, nullptr, time, 32);
    draw::Label(context, time, 30, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing, D2D1::RectF(right - 120, y, right, y + 44), White(), false);
    y += 46 + 10;
    // What plays: the cover, the words, previous / play / next.
    if (media.active) {
        D2D1_RECT_F row = D2D1::RectF(left, y, right, y + 60);
        Round(context, row, 18, White(.07f));
        Art(context, Island::Cover(context), D2D1::RectF(row.left + 9, row.top + 9, row.left + 51, row.top + 51), 11);
        draw::Label(context, media.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(row.left + 60, row.top + 11, row.right - 112, row.top + 30), White(),
                    false);
        draw::Label(context, media.artist, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(row.left + 60, row.top + 30, row.right - 112, row.top + 48), White(.6f), false);
        const float middle = row.top + 30;
        const struct {
            const char* glyph;
            int id;
            float x;
        } keys[] = {{"previous", kBack, row.right - 88}, {media.playing ? "pause" : "play", kPlay, row.right - 56}, {"next", kForward, row.right - 24}};
        for (const auto& key : keys) {
            glyphs::Draw(context, key.glyph, White(.95f), D2D1::Point2F(key.x, middle), key.id == kPlay ? 18.f : 15.f);
            spots.push_back({D2D1::RectF(key.x - 15, middle - 16, key.x + 15, middle + 16), key.id, Source::Media});
        }
        spots.push_back({D2D1::RectF(row.left, row.top, row.right - 104, row.bottom), kCover, Source::Media});
        y += 60 + 8;
    }
}

void Island::DrawDashboardWeek(ID2D1DeviceContext*& context, SYSTEMTIME& now, D2D1_RECT_F& week) {
    Round(context, week, 18, White(.07f));
    spots.push_back({week, kDashWeek, Source::None});
    SYSTEMTIME day = now;
    FILETIME file;
    SystemTimeToFileTime(&now, &file);
    ULARGE_INTEGER at{};
    at.LowPart = file.dwLowDateTime;
    at.HighPart = file.dwHighDateTime;
    const int fromMonday = (now.wDayOfWeek + 6) % 7;
    const float column = (week.right - week.left - 12) / 7;
    for (int i = 0; i < 7; ++i) {
        ULARGE_INTEGER shifted = at;
        shifted.QuadPart = at.QuadPart + (LONGLONG(i - fromMonday) * 24 * 3600 * 10000000LL);
        FILETIME shiftedFile{shifted.LowPart, shifted.HighPart};
        FileTimeToSystemTime(&shiftedFile, &day);
        const float x = week.left + 6 + i * column;
        const bool today = i == fromMonday;
        const D2D1_COLOR_F weekday = day.wDayOfWeek == 0 ? Rgb(colour::kSundayRed) : day.wDayOfWeek == 6 ? Rgb(colour::kMarkBlue) : White(.55f);
        draw::Label(context, DateText(day, L"ddd"), 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(x, week.top + 6, x + column, week.top + 22), weekday,
                    false);
        const D2D1_POINT_2F centre = D2D1::Point2F(x + column / 2, week.top + 37);
        if (today) Round(context, D2D1::RectF(centre.x - 12, centre.y - 12, centre.x + 12, centre.y + 12), 12, Rgb(colour::kTodayOrange));
        draw::Label(context, std::to_wstring(day.wDay), 12.5f, today ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                    D2D1::RectF(centre.x - 14, centre.y - 10, centre.x + 14, centre.y + 10), White(today ? 1.f : .9f), false);
    }
}

void Island::DrawDashboard(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    const float left = box.left + 14, right = box.right - 14;
    float y = box.top + 14;
    SYSTEMTIME now;
    GetLocalTime(&now);
    DrawDashboardDate(context, left, right, y, now);
    // Four tiles: the timer, the stash, the to-dos, the notifications.
    const float gap = 8, width = (right - left - gap) / 2;
    auto tile = [&](int column, int row, const char* glyph, D2D1_COLOR_F colour, const std::wstring& title, const std::wstring& line, int id) {
        D2D1_RECT_F place = D2D1::RectF(left + column * (width + gap), y + row * (58 + gap), left + column * (width + gap) + width, y + row * (58 + gap) + 58);
        Round(context, place, 18, White(.07f));
        Round(context, D2D1::RectF(place.left + 10, place.top + 10, place.left + 30, place.top + 30), 10, D2D1::ColorF(colour.r, colour.g, colour.b, .25f));
        glyphs::Draw(context, glyph, colour, D2D1::Point2F(place.left + 20, place.top + 20), 12);
        draw::Label(context, title, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(place.left + 36, place.top + 10, place.right - 10, place.top + 30),
                    White(.9f), false);
        draw::Label(context, line, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(place.left + 12, place.top + 34, place.right - 10, place.bottom - 6),
                    White(.62f), false);
        spots.push_back({place, id, Source::None});
    };
    DrawDashboardNotes(y, gap, tile);
    // The week, today marked.
    D2D1_RECT_F week = D2D1::RectF(left, y, right, y + 56);
    DrawDashboardWeek(context, now, week);
}

void Island::ShowDashboard(bool show) {
    KillTimer(surface.Handle(), kHover);
    hoverArmed = false;
    if (show == (content.kind == Kind::Dashboard)) return;
    if (show) {
        if (content.kind != Kind::Idle && content.kind != Kind::Compact) return;
        awayTicks = 0;
        Present(Content{Kind::Dashboard, 0, false}, 0);
        SetTimer(surface.Handle(), kAway, 150, nullptr);
        WatchOutside(IsWindowVisible(Handle()));
    } else {
        KillTimer(surface.Handle(), kAway);
        WatchOutside(false);
        Present(Resting(), 0);
        Rearrange();
    }
}

void Island::SelectDashboardAction() {
    for (const auto& item : activities) {
        if (item.kind == activity::Kind::Countdown || item.kind == activity::Kind::Timer) {
            const auto copy = item;
            ShowDashboard(false);
            activity::OpenItem(copy);
            return;
        }
    }
    std::vector<GlassMenuItem> rows = {{1, loc::T(L"타이머 1분")},  {2, loc::T(L"타이머 5분")},  {3, loc::T(L"타이머 10분")},
                                       {4, loc::T(L"타이머 30분")}, {5, loc::T(L"집중 25분")}};
    POINT point{};
    GetCursorPos(&point);
    const int choice = glass_menu::Run(rows, point);
    const double minutes[] = {0, 1, 5, 10, 30, 25};
    if (choice >= 1 && choice <= 5) {
        ShowDashboard(false);
        activity::oriel::StartCountdown(minutes[choice] * 60, choice == 5);
    }
    return;
}

void Island::PressDashboard(float x, float y) {
    int id = 0;
    for (auto it = spots.rbegin(); it != spots.rend() && !id; ++it)
        if (Inside(it->rect, x, y)) id = it->id;
    if (!id || fixedProbe) return;
    switch (id) {
    case kBack:
    case kPlay:
    case kForward:
        if (session) {
            if (id == kBack) session->Previous();
            else if (id == kPlay) session->PlayPause();
            else session->Next();
        }
        return;
    case kCover:
        ShowDashboard(false);
        MediaCard::OpenApp(media.appId);
        return;
    case kDashTimer: {
        return SelectDashboardAction();
    }
    case kDashStash:
        ShowDashboard(false);
        if (activity::oriel::openStash) activity::oriel::openStash();
        return;
    case kDashNotices:
        ShowDashboard(false);
        if (openNotices) openNotices();
        return;
    case kDashWeek:
        ShowDashboard(false);
        if (openCalendar) openCalendar();
        return;
    default:
        return;
    }
}

bool Island::UpdatePillHover(WPARAM& wParam) {
    if (wParam == kMinute) {
        ArmMinute();
        if (content.kind == Kind::Idle || content.kind == Kind::Dashboard) {
            const auto wanted = TargetShape(content);
            if (std::fabs(wanted.left - to.left) > .5f || std::fabs(wanted.bottom - to.bottom) > .5f) {
                from = current;
                to = wanted;
                spring.Reset(0);
                spring.Target(1);
                surface.SetInputArea(Covered(D2D1::RectF(std::min(from.left, to.left), std::min(from.top, to.top), std::max(from.right, to.right), std::max(from.bottom, to.bottom))));
                if (style::Animations()) FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
                else current = to;
            }
            if (IsWindowVisible(surface.Handle()) && !FrameClock::Instance().Running(this)) Render();
        }
        return true;
    }
    return false;
}

// Resting the pointer on the pill opens the day; once open, leaving it for a moment folds it.
bool Island::PillHover(UINT message, WPARAM w, LPARAM l) {
    if (!pilled) return false;
    if (message == WM_MOUSEMOVE) {
        const float scale = surface.Scale();
        const float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
        if ((content.kind == Kind::Idle || content.kind == Kind::Compact) && Inside(current, x, y) && !hoverArmed && !gestureDown) {
            hoverArmed = true;
            SetTimer(surface.Handle(), kHover, content.kind == Kind::Idle ? 380 : 650, nullptr);
        }
        return false;
    }
    if (message != WM_TIMER) return false;
    POINT at;
    RECT window;
    GetCursorPos(&at);
    GetWindowRect(surface.Handle(), &window);
    const float scale = surface.Scale();
    const float x = (at.x - window.left) / scale, y = (at.y - window.top) / scale;
    if (w == kHover) {
        KillTimer(surface.Handle(), kHover);
        hoverArmed = false;
        const bool held = GetAsyncKeyState(VK_LBUTTON) < 0;
        if (!held && (content.kind == Kind::Idle || content.kind == Kind::Compact) && Inside(current, x, y)) ShowDashboard(true);
        return true;
    }
    if (w == kAway) {
        if (content.kind != Kind::Dashboard) {
            KillTimer(surface.Handle(), kAway);
            return true;
        }
        if (dashHeld) return true;
        const D2D1_RECT_F around = D2D1::RectF(to.left - 14, to.top - 14, to.right + 14, to.bottom + 14);
        awayTicks = Inside(around, x, y) ? 0 : awayTicks + 1;
        if (awayTicks >= 3) ShowDashboard(false);
        return true;
    }
    return UpdatePillHover(w);
}

}  // namespace otb
