#include "desktop/WidgetTiles.h"
#include "gfx/Colours.h"
#include "ui/Loc.h"

#include <algorithm>
#include <cmath>

#include "desktop/Holidays.h"
#include "system/GoogleTasks.h"
#include "ui/Draw.h"
#include "ui/MediaCard.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

D2D1_COLOR_F FromHsl(double h, double s, double l, int alpha) {
    double c = (1 - std::abs(2 * l - 1)) * s, x = c * (1 - std::abs(std::fmod(h / 60, 2) - 1)), m = l - c / 2;
    double r = h < 60 ? c : h < 120 ? x : h < 240 ? 0 : h < 300 ? x : c;
    double g = h < 60 ? x : h < 180 ? c : h < 240 ? x : 0;
    double b = h < 120 ? 0 : h < 180 ? x : h < 300 ? c : x;
    return Argb(alpha, int((r + m) * 255), int((g + m) * 255), int((b + m) * 255));
}

double Luminance(const D2D1_COLOR_F& c) { return c.r * .2126 + c.g * .7152 + c.b * .0722; }

int DaysIn(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : days[month - 1];
}

int Weekday(int year, int month, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 3) year -= 1;
    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

}  // namespace

TileScheme TileScheme::Tinted(COLORREF average) {
    // TileScheme.Tinted(average, bright = luminance > .5).
    double r = GetRValue(average) / 255.0, g = GetGValue(average) / 255.0, b = GetBValue(average) / 255.0;
    double high = std::max({r, g, b}), low = std::min({r, g, b}), range = high - low, hue = 0;
    if (range > .001) hue = high == r ? 60 * std::fmod((g - b) / range + 6, 6) : high == g ? 60 * ((b - r) / range + 2) : 60 * ((r - g) / range + 4);
    double light = (high + low) / 2, saturation = range < .001 ? 0 : range / (1 - std::abs(2 * light - 1));
    bool bright = (GetRValue(average) * .2126 + GetGValue(average) * .7152 + GetBValue(average) * .0722) / 255 > .5;
    D2D1_COLOR_F ink = bright ? FromHsl(hue, std::min(1.0, saturation * .7 + .45), .2, 255) : FromHsl(hue, std::min(.35, saturation), .95, 255);
    TileScheme scheme;
    scheme.ink = ink;
    scheme.muted = D2D1::ColorF(ink.r, ink.g, ink.b, 190 / 255.f);
    scheme.track = D2D1::ColorF(ink.r, ink.g, ink.b, 52 / 255.f);
    scheme.fill = D2D1::ColorF(ink.r, ink.g, ink.b, 96 / 255.f);
    scheme.surface = bright ? FromHsl(hue, std::min(.5, saturation), std::max(.35, light - .08), 62) : D2D1::ColorF(colour::kWhite, 34 / 255.f);
    return scheme;
}

TileScheme TileScheme::Plain(bool dark) {
    TileScheme scheme;
    scheme.ink = dark ? D2D1::ColorF(colour::kWidgetPale) : D2D1::ColorF(colour::kWidgetDark);
    scheme.muted = dark ? D2D1::ColorF(colour::kWidgetDarkMuted) : D2D1::ColorF(colour::kWidgetMuted);
    scheme.track = scheme.fill = dark ? D2D1::ColorF(colour::kWidgetDarkTrack) : D2D1::ColorF(colour::kWidgetTrack);
    scheme.surface = dark ? D2D1::ColorF(colour::kWidgetDarkCard) : D2D1::ColorF(colour::kWidgetCard);
    return scheme;
}

TileScheme TileScheme::Navy() {
    TileScheme scheme;
    scheme.ink = D2D1::ColorF(colour::kWhite);
    scheme.muted = D2D1::ColorF(colour::kWidgetNavyMuted);
    scheme.track = scheme.fill = D2D1::ColorF(colour::kWhite, 0x40 / 255.f);
    scheme.surface = D2D1::ColorF(colour::kWidgetNavyTrack);
    scheme.navy = true;
    return scheme;
}

bool WidgetTile::Known() const {
    if (family == L"clock-digital" || family == L"calendar") return true;
    if (family == L"weather") return columns <= 2;
    if (family == L"moon" || family == L"rain" || family == L"gauges" || family == L"clock-analog" || family == L"clock-dual") return true;
    if (family == L"power-list") return rows == 2;
    if (family == L"care") return true;
    if (family == L"player") return true;
    if (family == L"search") return rows == 1;
    if (family == L"todo") return columns >= 2;
    if (family == L"briefing") return columns == 4 && rows == 2;
    if (family == L"date") return rows <= 2 && columns <= 2;
    if (family == L"progress" || family == L"system" || family == L"ai-usage" || family == L"network" || family == L"storage") return columns >= 2;
    if (family == L"apps") return columns >= 2;
    if (family == L"photo") return columns >= 2 && rows >= 2;
    return false;
}

void WidgetTile::Draw(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    spots.clear();
    if (photo && GetTickCount64() >= photoDue) {
        photo.Reset();
        photoSource.Reset();
    }
    if (family == L"clock-digital") DrawClock(context, scheme, now);
    else if (family == L"calendar") DrawCalendar(context, scheme, now);
    else if (family == L"weather") DrawWeather(context, scheme);
    else if (family == L"power-list") DrawPowerList(context, scheme);
    else if (family == L"care") DrawCare(context, scheme);
    else if (family == L"player") DrawPlayer(context, scheme);
    else if (family == L"search") DrawSearch(context, scheme);
    else if (family == L"moon") DrawMoon(context, scheme);
    else if (family == L"rain") DrawRain(context, scheme);
    else if (family == L"gauges") DrawGauges(context, scheme);
    else if (family == L"clock-analog") DrawAnalog(context, scheme, now);
    else if (family == L"clock-dual") DrawDual(context, scheme, now);
    else if (family == L"todo") DrawTodo(context, scheme);
    else if (family == L"briefing") DrawBriefing(context, scheme, now);
    else if (family == L"date") DrawDate(context, scheme, now);
    else if (family == L"progress") DrawProgress(context, scheme, now);
    else if (family == L"system") DrawSystem(context, scheme);
    else if (family == L"ai-usage") DrawAiUsage(context, scheme);
    else if (family == L"network") DrawNetwork(context, scheme);
    else if (family == L"storage") DrawStorage(context, scheme);
    else if (family == L"apps") DrawApps(context, scheme);
    else if (family == L"photo") DrawPhoto(context, scheme);
}

UINT WidgetTile::NextChange(const SYSTEMTIME& now) const {
    // The weather asks again each minute (its own 30-minute spacing decides); device levels every 10 s (30 on battery,
    // as C# TileDevices); the care bars every 30 s.
    SYSTEM_POWER_STATUS power{};
    bool battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
    if (family == L"weather" || family == L"rain") return 60000;
    if (family == L"gauges") return battery ? 30000 : 10000;
    if (family == L"moon") return 3600000;
    // The second hand only moves on external power.
    if (family == L"clock-analog" && !battery) return 1000 - now.wMilliseconds + 5;
    if (family == L"power-list") return battery ? 30000 : 10000;
    if (family == L"care") return 30000;
    // The player draws again when the media changes (MediaSession posts); the search tile never changes.
    if (family == L"player" || family == L"search") return 3600000;
    // The load and the network rates every 3 s (10 on battery); the first reading comes a second after the first draw.
    if (family == L"system") return load < 0 ? 1000 : battery ? 10000 : 3000;
    if (family == L"network") return downRate < 0 ? 1000 : battery ? 10000 : 3000;
    if (family == L"storage" || family == L"apps" || family == L"ai-usage" || family == L"todo") return 30000;
    if (family == L"photo") {
        ULONGLONG tick = GetTickCount64();
        return photoDue > tick ? UINT(photoDue - tick) + 20 : 1000;
    }
    // Clocks and calendars change with the minute (the year's progress too).
    return UINT((60 - now.wSecond) * 1000 - now.wMilliseconds + 20);
}

void WidgetTile::DrawClock(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // DigitalClockTile (2 x 2): the date ("M월 d일\ndddd", 14 semibold) 16 in from the top left; at the bottom left
    // (16 in, 14 up) the period (12, faint, 8 above the line's foot) and the time (h:mm, 38 semibold).
    float w = Width(), h = Height();
    wchar_t time[16];
    const std::wstring date = loc::Date(now, L"M월 d일\ndddd");
    swprintf(time, 16, L"%d:%02d", now.wHour % 12 == 0 ? 12 : now.wHour % 12, now.wMinute);
    const wchar_t* period = now.wHour < 12 ? L"오전" : L"오후";
    bool wide = columns == 4, tall = rows == 2;
    if (tall && !wide) {
        float dateHeight = TextHeight(date, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, w - 32, h);
        Label(context, date, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(16, 16, w - 16, 16 + dateHeight), scheme.ink, true, true);
        float clockHeight = TextHeight(time, 38, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 100), periodHeight = TextHeight(period, 12, DWRITE_FONT_WEIGHT_NORMAL, 100, 40);
        float periodWidth = TextWidth(period, 12, DWRITE_FONT_WEIGHT_NORMAL) + 1, foot = h - 14;
        Label(context, period, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(16, foot - 8 - periodHeight, 16 + periodWidth, foot - 8), scheme.muted, false, true);
        float clockLeft = 16 + periodWidth + 4;
        Label(context, time, 38, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(clockLeft, foot - clockHeight, w - 12, foot), scheme.ink, false, true);
        return;
    }
    // The other spans: the period over the time, centred (the wide ones keep the time on the centre line).
    float size = wide ? (tall ? 60.f : 44.f) : tall ? 38.f : columns == 1 ? 22.f : 24.f, periodSize = tall ? 12.f : 11.f;
    float clockHeight = TextHeight(time, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, 400, 100), periodHeight = TextHeight(period, periodSize, DWRITE_FONT_WEIGHT_NORMAL, 100, 40);
    float top = (h - clockHeight - periodHeight) / 2;
    Label(context, period, periodSize, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, top, w, top + periodHeight), scheme.muted, false, true);
    Label(context, time, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, top + periodHeight, w, top + periodHeight + clockHeight), scheme.ink, false, true);
}

void WidgetTile::ResolveCalendarMonth(int& month, int& year) {
    month = (month % 12 + 12) % 12 + 1;
    if (holidayYear != year) {
        holidays = HolidaysFor(year);
        holidayYear = year;
    }
}

void WidgetTile::DrawTodayHighlight(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, bool& large,
    auto& todayFill, int& day, D2D1_RECT_F& box) {
    if (calendarShift == 0 && day == now.wDay) {
        float r = large ? 12.f : 5.f;
        // On a widget colour today is a white face with dark ink.
        todayFill->SetColor(scheme.coloured ? D2D1::ColorF(colour::kWhite, 240 / 255.f) : scheme.track);
        context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), todayFill.Get());
    }
}

void WidgetTile::HandleCalendarNavigation(ID2D1DeviceContext*& context, auto& scheme, float& key, float& arrow,
    float& titleSize, float& left, float& top, float& right, const std::wstring& title, float& header) {
    D2D1_RECT_F previous = D2D1::RectF(left, top + (header - key) / 2, left + key, top + (header + key) / 2);
    D2D1_RECT_F next = D2D1::RectF(right - key, previous.top, right, previous.bottom);
    Label(context, L"‹", arrow, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, previous, scheme.ink, false);
    Label(context, L"›", arrow, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, next, scheme.ink, false);
    D2D1_RECT_F titleBox = D2D1::RectF(previous.right, top, next.left, top + header);
    Label(context, title, titleSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, titleBox, scheme.ink, false);
    spots.push_back(Spot{previous, 1});
    spots.push_back(Spot{titleBox, 2});
    spots.push_back(Spot{next, 3});
}

struct WidgetTile::CalendarLayout {
    bool large;
    float width, height, margin;
    float titleSize, nameSize, daySize;
    float key, arrow;
};

void WidgetTile::DrawCalendarDays(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now,
    CalendarLayout& layout, int year, int month, bool pale, D2D1_COLOR_F sunday) {
    D2D1_COLOR_F saturday = pale ? D2D1::ColorF(colour::kWidgetNavyFill) : D2D1::ColorF(colour::kWidgetNavy);
    if (scheme.coloured) {
        sunday = D2D1::ColorF(colour::kWidgetWarn);
        saturday = D2D1::ColorF(colour::kWidgetCool);
    }
    float left = layout.margin, right = layout.width - layout.margin, top = layout.margin;
    SYSTEMTIME first{};
    first.wYear = WORD(year);
    first.wMonth = WORD(month);
    first.wDay = 1;
    const std::wstring title = loc::Date(first, layout.large || (calendarShift != 0 && year != now.wYear) ? L"yyyy년 M월" : L"M월");
    float titleHeight = TextHeight(title, layout.titleSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60), header = std::max(layout.key, titleHeight);
    HandleCalendarNavigation(context, scheme, layout.key, layout.arrow, layout.titleSize, left, top, right, title, header);
    float namesTop = top + header + (layout.large ? 8 : 2), nameHeight = TextHeight(L"일", layout.nameSize, DWRITE_FONT_WEIGHT_NORMAL, 100, 40);
    float cell = (right - left) / 7;
    const wchar_t* names[] = {L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
    for (int c = 0; c < 7; ++c)
        Label(context, names[c], layout.nameSize, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left + c * cell, namesTop, left + (c + 1) * cell, namesTop + nameHeight),
              c == 0 ? sunday : c == 6 ? saturday : scheme.muted, false);
    int offset = Weekday(year, month, 1), count = DaysIn(year, month), weeks = (offset + count + 6) / 7;
    float gridTop = namesTop + nameHeight + (layout.large ? 6 : 2), gridBottom = layout.height - (layout.large ? 14 : layout.margin), row = (gridBottom - gridTop) / weeks;
    Com<ID2D1SolidColorBrush> todayFill;
    context->CreateSolidColorBrush(scheme.track, todayFill.Put());
    for (int i = 0; i < weeks * 7; ++i) {
        int day = i - offset + 1;
        if (day < 1 || day > count) continue;
        int column = i % 7, line = i / 7;
        float pad = layout.large ? 2.f : 0.f;
        D2D1_RECT_F box = D2D1::RectF(left + column * cell + pad, gridTop + line * row + pad, left + (column + 1) * cell - pad, gridTop + (line + 1) * row - pad);
        auto holiday = holidays.find(year * 10000 + month * 100 + day);
        bool isHoliday = holiday != holidays.end();
        DrawTodayHighlight(context, scheme, now, layout.large, todayFill, day, box);
        D2D1_COLOR_F ink = isHoliday || column == 0 ? sunday : column == 6 ? saturday : scheme.ink;
        if (scheme.coloured && calendarShift == 0 && day == now.wDay) ink = D2D1::ColorF(colour::kWidgetOnFill);
        Label(context, std::to_wstring(day), layout.daySize, isHoliday ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, ink, false);
    }
}

void WidgetTile::DrawCalendar(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // CalendarTile (2 x 2): margin 8; "‹" (18 in a 24 key), the month (16 semibold; "yyyy년 M월" when another year is
    // shown), "›"; the weekday names (11; Sunday and Saturday coloured, the rest faint); the month's weeks (12.5, today on
    // the track colour, holidays red and semibold). 4 x 4 is a full page with larger type.
    bool large = columns >= 3 || rows >= 3;
    CalendarLayout layout{large, Width(), Height(), large ? 18.f : 8.f,
                          large ? 24.f : 16.f, large ? 15.f : 11.f, large ? 20.f : 12.5f,
                          large ? 38.f : 24.f, large ? 26.f : 18.f};
    int month = now.wMonth - 1 + calendarShift, year = now.wYear + (month < 0 ? (month - 11) / 12 : month / 12);
    ResolveCalendarMonth(month, year);
    bool pale = Luminance(scheme.ink) > .5;
    D2D1_COLOR_F sunday = pale ? D2D1::ColorF(colour::kWidgetRed) : D2D1::ColorF(colour::kWidgetDeepRed);
    DrawCalendarDays(context, scheme, now, layout, year, month, pale, sunday);
}

bool WidgetTile::Press(int id) {
    if (family == L"todo") {
        if (id == 299) return google_tasks::PromptAdd(host);
        return id >= 200 && FinishTodo(id - 200);
    }
    if (id >= kAskPrevious && id <= kAskSearch) {
        if (action) action(id);
        return false;
    }
    if (family == L"apps") {
        if (const Pin* pin = App(id)) {
            if (!pin->appId.empty()) MediaCard::OpenApp(pin->appId);
            else shell::Open(!pin->target.empty() ? pin->target : pin->executable);
        }
        return false;
    }
    if (family == L"care" && id == 10) {
        shell::Open(L"ms-settings:storagesense");
        return false;
    }
    if (family != L"calendar") return false;
    // Step: a month back or on (at most 1200); the title returns to this month.
    if (id == 1) calendarShift = std::max(-1200, calendarShift - 1);
    else if (id == 3) calendarShift = std::min(1200, calendarShift + 1);
    else if (id == 2) calendarShift = 0;
    else return false;
    return true;
}

}  // namespace otb
