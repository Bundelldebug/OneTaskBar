// The moon, rain, round battery, analog clock and dual clock tiles (C# MoonTile, RainTile, GaugeTile,
// AnalogClockTile, DualClockTile).
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "custom/Widgets.h"
#include "custom/Power.h"
#include "ui/BatteryPill.h"
#include "ui/Loc.h"
#include "ui/Style.h"
#include "desktop/WidgetTiles.h"
#include "desktop/CityClock.h"
#include "shell/Pins.h"
#include "system/Cities.h"
#include "system/DeviceLevels.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

constexpr double kPi = 3.14159265358979;

std::wstring ZoneName(const std::wstring& id) {
    const auto* city = cities::Find(id);
    return city ? city->name : id;
}

// Windows' entry for a zone. Finding it walks every zone in the registry (some 35 ms), so the last one found is kept.
const DYNAMIC_TIME_ZONE_INFORMATION* FindZone(const std::wstring& id) {
    static DYNAMIC_TIME_ZONE_INFORMATION found{};
    static std::wstring last;
    if (!last.empty() && last == id) return &found;
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &zone) == ERROR_SUCCESS; ++i)
        if (id == zone.TimeZoneKeyName) {
            found = zone;
            last = id;
            return &found;
        }
    return nullptr;
}

// The time there for the local time `now`, and its distance in hours; false when Windows does not know the zone.
bool TimeThere(const std::wstring& id, SYSTEMTIME& there, double& hours) {
    if (const DYNAMIC_TIME_ZONE_INFORMATION* kept = FindZone(id)) {
        DYNAMIC_TIME_ZONE_INFORMATION zone = *kept;
        SYSTEMTIME utc, local;
        GetSystemTime(&utc);
        GetLocalTime(&local);
        TIME_ZONE_INFORMATION forYear{};
        if (!GetTimeZoneInformationForYear(utc.wYear, &zone, &forYear) || !SystemTimeToTzSpecificLocalTime(&forYear, &utc, &there)) return false;
        FILETIME a, b;
        SystemTimeToFileTime(&there, &a);
        SystemTimeToFileTime(&local, &b);
        auto ticks = [](const FILETIME& t) { return (long long)(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
        hours = std::round((ticks(a) - ticks(b)) / 36000000000.0 * 10) / 10;
        return true;
    }
    return false;
}

void FillPath(ID2D1DeviceContext* context, const char* data, const D2D1_RECT_F& box, D2D1_COLOR_F color) {
    // A Path with Stretch=Uniform.
    auto path = glyphs::Path(data);
    D2D1_RECT_F bounds;
    if (!path || FAILED(path->GetBounds(nullptr, &bounds)) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
    float bw = bounds.right - bounds.left, bh = bounds.bottom - bounds.top, w = box.right - box.left, h = box.bottom - box.top;
    float scale = std::min(w / bw, h / bh);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) *
                          D2D1::Matrix3x2F::Translation(box.left + (w - bw * scale) / 2 - bounds.left * scale, box.top + (h - bh * scale) / 2 - bounds.top * scale) * before);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillGeometry(path.Get(), brush.Get());
    context->SetTransform(before);
}

Com<ID2D1StrokeStyle> RoundCaps() {
    Com<ID2D1StrokeStyle> style;
    Graphics::Instance().D2DFactory()->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0,
                                                        reinterpret_cast<ID2D1StrokeStyle**>(style.Put()));
    return style;
}

// An arc of the gauge ring from 135 degrees over `percent` of 270.
void Sweep(ID2D1DeviceContext* context, D2D1_POINT_2F centre, int percent, ID2D1Brush* brush, ID2D1StrokeStyle* caps, float width = 5) {
    if (percent <= 0) return;
    const float radius = 25;
    auto at = [&](double degrees) {
        return D2D1::Point2F(centre.x + float(radius * std::cos(degrees * kPi / 180)), centre.y + float(radius * std::sin(degrees * kPi / 180)));
    };
    double angle = 135 + 270 * std::min(100, percent) / 100.0;
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(reinterpret_cast<ID2D1PathGeometry1**>(path.Put()))) || FAILED(path->Open(sink.Put()))) return;
    sink->BeginFigure(at(135), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(at(angle), D2D1::SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  angle - 135 > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    context->DrawGeometry(path.Get(), brush, width, caps);
}

}  // namespace

std::wstring city_clock::Name(const std::wstring& zone) { return ZoneName(zone); }

void WidgetTile::DrawMoon(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // MoonTile: a 64 track disc with the lit part over it. Phase from the new moon of 2000-01-06 18:14 UTC.
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    double now = double((unsigned long long)(time.dwHighDateTime) << 32 | time.dwLowDateTime) / 864000000000.0;
    SYSTEMTIME first{2000, 1, 4, 6, 18, 14, 0, 0};
    FILETIME start;
    SystemTimeToFileTime(&first, &start);
    double cycles = (now - double((unsigned long long)(start.dwHighDateTime) << 32 | start.dwLowDateTime) / 864000000000.0) / 29.530588853;
    double phase = cycles - std::floor(cycles);
    bool waning = phase > .5;
    double fold = waning ? 1 - phase : phase;
    const float radius = 32;
    float inner = std::max(.01f, float(radius * std::abs(std::cos(2 * kPi * fold))));
    D2D1_POINT_2F centre = D2D1::Point2F(Width() / 2, Height() / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.track, brush.Put());
    context->FillEllipse(D2D1::Ellipse(centre, radius, radius), brush.Get());
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(reinterpret_cast<ID2D1PathGeometry1**>(path.Put()))) || FAILED(path->Open(sink.Put()))) return;
    D2D1_POINT_2F top = D2D1::Point2F(centre.x, centre.y - radius), bottom = D2D1::Point2F(centre.x, centre.y + radius);
    sink->BeginFigure(top, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddArc(D2D1::ArcSegment(bottom, D2D1::SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink->AddArc(D2D1::ArcSegment(top, D2D1::SizeF(inner, radius), 0, fold < .25 ? D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE : D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    // A waning moon is lit on the left.
    if (waning) context->SetTransform(D2D1::Matrix3x2F::Scale(-1, 1, centre) * before);
    brush->SetColor(scheme.ink);
    context->FillGeometry(path.Get(), brush.Get());
    context->SetTransform(before);
}

void WidgetTile::DrawRain(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // RainTile: the umbrella (28) over the chance (15 semibold, 4 above), centred.
    Weather& weather = Weather::Instance();
    weather.Request(host, kRefresh);
    WeatherReport report;
    std::wstring percent = weather.Current(report) ? std::to_wstring(report.rainPercent) + L"%" : L"--";
    float textHeight = TextHeight(percent, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, 100, 40), top = (Height() - 28 - 4 - textHeight) / 2, cx = Width() / 2;
    FillPath(context, "M12,2 A10,10 0 0 0 2,12 L22,12 A10,10 0 0 0 12,2 Z M11,12 L13,12 L13,19 A3,3 0 0 1 7,19 L9,19 A1,1 0 0 0 11,19 Z",
             D2D1::RectF(cx - 14, top, cx + 14, top + 28), scheme.ink);
    Label(context, percent, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, top + 32, Width(), top + 32 + textHeight), scheme.ink, false, true);
}

void WidgetTile::DrawGaugeStops(ID2D1DeviceContext*& context, auto& scheme, auto& items, int& across, float& cell,
    float& tall, float& scale, float& top) {
    auto caps = RoundCaps();
    Com<ID2D1SolidColorBrush> track, ink;
    context->CreateSolidColorBrush(scheme.track, track.Put());
    context->CreateSolidColorBrush(scheme.ink, ink.Put());
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    for (size_t i = 0; i < items.size(); ++i) {
        float cx = (int(i) % across + .5f) * cell, cy = top + (int(i) / across + .5f) * tall;
        context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(cx - 30 * scale, cy - 30 * scale) * before);
        D2D1_POINT_2F centre = D2D1::Point2F(30, 28);
        float ring = float(custom::widgets.ring);
        Sweep(context, centre, 100, track.Get(), caps.Get(), ring);
        if (!items[i].icon) continue;
        // Charging: the taskbar's charging colours (the charge animation's last frame) and a bolt before the number.
        Com<ID2D1LinearGradientBrush> run;
        if (items[i].charging) {
            D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour::kClockRingStart)}, {.48f, D2D1::ColorF(colour::kClockRingMiddle)}, {1.f, D2D1::ColorF(colour::kClockRingEnd)}};
            float blend = (std::sin(custom::kEndPhase * 6.2831853f) + 1) / 2;
            auto mix = [blend](D2D1_COLOR_F a, D2D1_COLOR_F b) { return D2D1::ColorF(a.r + (b.r - a.r) * blend, a.g + (b.g - a.g) * blend, a.b + (b.b - a.b) * blend); };
            D2D1_GRADIENT_STOP mixed[] = {{0.f, mix(stops[0].color, stops[1].color)}, {.48f, mix(stops[1].color, stops[2].color)}, {1.f, mix(stops[2].color, stops[0].color)}};
            Com<ID2D1GradientStopCollection> collection;
            collection = gradient::Stops(context, mixed, 3);
            if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(5, 0), D2D1::Point2F(55, 0)), collection.Get(), run.Put());
        }
        // Not charging: the level colour (green, red at 20 % or less), as the C# phone-style rings.
        Com<ID2D1SolidColorBrush> level;
        context->CreateSolidColorBrush(scheme.Level(items[i].level), level.Put());
        Sweep(context, centre, items[i].level, run ? static_cast<ID2D1Brush*>(run.Get()) : static_cast<ID2D1Brush*>(level.Get()), caps.Get(), ring);
        if (!budsSymbol.Output(context, items[i].name, scheme.ink, D2D1::Point2F(30, 25), 20))
            glyphs::Draw(context, items[i].icon, scheme.ink, D2D1::Point2F(30, 25), 20);
        Label(context, (items[i].charging ? L"⚡" : L"") + std::to_wstring(items[i].level), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(0, 40, 60, 55), scheme.ink, false, true);
    }
    context->SetTransform(before);
}

void WidgetTile::DrawGauges(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // GaugeTile: a ring of 60 per battery (the PC, then connected devices), as many as the tile has cells, in a grid
    // as wide as the tile with centred rows; each grows to its cell, at most 112 high, 6 around.
    float w = Width(), h = Height();
    struct Item {
        const char* icon;
        int level;
        bool charging = false;
        std::wstring name;
    };
    std::vector<Item> items;
    // like the phone widget, every slot (up to four) is always drawn; the rest stay empty rings.
    int pc = pcReader ? pcReader() : PcBattery(), slots = std::min(4, columns * rows);
    if (pc >= 0) {
        bool connected = false;
        BatteryLevel(connected);
        items.push_back({"laptop", pc, connected, L""});
    }
    for (const auto& device : deviceReader ? deviceReader() : ConnectedLevels())
        if (int(items.size()) < slots) items.push_back({device.icon, device.level, false, device.name});
    while (int(items.size()) < std::max(1, slots)) items.push_back({nullptr, -1, false, L""});
    int across = std::min(int(items.size()), columns), down = int(std::ceil(items.size() / double(across)));
    float cell = w / across, scale = std::max(1.f, std::min((cell - 12) / 60, 112.f / 60)), tall = 60 * scale + 12;
    // A single row tile has no room for the growth.
    if (tall * down > h) {
        scale = std::max(.5f, (h / down - 12) / 60);
        tall = 60 * scale + 12;
    }
    float top = (h - tall * down) / 2;
    DrawGaugeStops(context, scheme, items, across, cell, tall, scale, top);
}

void WidgetTile::DrawAnalog(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // AnalogClockTile: the face fills a two-row tile (its width less 12), is 72 in a 1 x 1, and sits 8 from the left of
    // a 2 x 1 with the date beside it. The second hand shows on external power only.
    float w = Width(), h = Height();
    float size = rows == 2 ? Span(2) - 12 : 72.f;
    float left = rows == 2 || columns == 1 ? (w - size) / 2 : 8, top = (h - size) / 2;
    D2D1_POINT_2F centre = D2D1::Point2F(left + size / 2, top + size / 2);
    auto caps = RoundCaps();
    D2D1_COLOR_F dialInk = style::Glass95() ? D2D1::ColorF(colour::kDialInk) : scheme.ink;
    D2D1_COLOR_F dialMuted = style::Glass95() ? D2D1::ColorF(colour::kDialMuted) : scheme.muted;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(scheme.muted, brush.Put());
    if (style::Glass95()) {
        brush->SetColor(D2D1::ColorF(colour::kFluidWhite));
        context->FillEllipse(D2D1::Ellipse(centre, size / 2, size / 2), brush.Get());
    }
    for (int i = 0; i < 60; ++i) {
        double angle = i * kPi / 30, inner = i % 5 == 0 ? .84 : .92;
        D2D1_POINT_2F from = D2D1::Point2F(left + size * float(.5 + .48 * inner * std::sin(angle) * 1.04), top + size * float(.5 - .48 * inner * std::cos(angle) * 1.04));
        D2D1_POINT_2F to = D2D1::Point2F(left + size * float(.5 + .49 * std::sin(angle)), top + size * float(.5 - .49 * std::cos(angle)));
        brush->SetColor(i % 5 == 0 ? dialInk : dialMuted);
        context->DrawLine(from, to, brush.Get(), size * (i % 5 == 0 ? .012f : .004f));
    }
    auto hand = [&](double degrees, float length, float thickness, D2D1_COLOR_F color) {
        double angle = degrees * kPi / 180;
        brush->SetColor(color);
        context->DrawLine(centre, D2D1::Point2F(centre.x + float(length * std::sin(angle)), centre.y - float(length * std::cos(angle))), brush.Get(), thickness, caps.Get());
    };
    hand((now.wHour % 12 + now.wMinute / 60.0) * 30, size * .25f, size * .028f, dialInk);
    hand(now.wMinute * 6, size * .38f, size * .022f, dialInk);
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power) || power.ACLineStatus != 0) hand(now.wSecond * 6, size * .42f, std::max(.6f, size * .006f), D2D1::ColorF(colour::kDialSecond));
    if (rows == 2 || columns == 1) return;
    const std::wstring date = loc::Date(now, L"dddd,\nM월 d일");
    Label(context, date, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(92, 0, w - 10, h), scheme.ink, true);
}

void WidgetTile::DrawClockHalf(ID2D1DeviceContext*& context, auto& scheme, const SYSTEMTIME& now, float& height, float& width,
    std::wstring& id, std::wstring& here, SYSTEMTIME& there, auto& gap) {
    auto longDate = [](const SYSTEMTIME& t) { return loc::Date(t, L"M월 d일 dddd"); };
    bool vertical = columns == 2 && rows == 2;
    float main = columns == 4 && rows == 2 ? 38.f : columns == 2 && rows == 1 ? 18.f : 28.f, placeSize = columns == 4 && rows == 2 ? 15.f : 11.f;
    bool noted = rows == 2 || columns == 4;
    for (int i = 0; i < 2; ++i) {
        D2D1_RECT_F half = vertical ? D2D1::RectF(0, i * height / 2, width, (i + 1) * height / 2) : D2D1::RectF(i * width / 2, 0, (i + 1) * width / 2, height);
        if (i) {
            Com<ID2D1SolidColorBrush> fill;
            context->CreateSolidColorBrush(scheme.track, fill.Put());
            context->FillRectangle(half, fill.Get());
        }
        const SYSTEMTIME& time = i ? there : now;
        std::wstring name = i ? ZoneName(id) : here;
        std::wstring note = rows == 2 ? (i ? std::wstring(gap) : std::wstring(L"현재 시간대")) : longDate(time);
        wchar_t clock[16];
        swprintf(clock, 16, L"%d:%02d", time.wHour % 12 == 0 ? 12 : time.wHour % 12, time.wMinute);
        const wchar_t* period = time.wHour < 12 ? L"오전" : L"오후";
        float placeHeight = TextHeight(L"가", placeSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, 200, 60);
        float clockHeight = TextHeight(clock, main, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 80);
        float noteHeight = noted ? TextHeight(L"가", 10, DWRITE_FONT_WEIGHT_NORMAL, 200, 40) : 0;
        float y = (half.top + half.bottom - placeHeight - clockHeight - noteHeight) / 2, cx = (half.left + half.right) / 2;
        Label(context, name, placeSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(half.left, y, half.right, y + placeHeight), scheme.ink, false, true);
        y += placeHeight;
        float clockWidth = TextWidth(clock, main, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1;
        Label(context, clock, main, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(cx - clockWidth, y, cx + clockWidth, y + clockHeight), scheme.ink, false, true);
        float periodHeight = TextHeight(period, 10, DWRITE_FONT_WEIGHT_NORMAL, 60, 40), foot = y + clockHeight - main * .16f;
        Label(context, period, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing,
              D2D1::RectF(half.left, foot - periodHeight, cx - clockWidth / 2 - 3, foot), scheme.muted, false, true);
        if (noted)
            Label(context, note, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(half.left, y + clockHeight, half.right, y + clockHeight + noteHeight), scheme.ink, false,
                  true);
    }
}

void WidgetTile::DrawDual(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    // DualClockTile: here and the chosen zone, one above the other in a 2 x 2, else side by side; the second half on
    // the track colour. Place (11, 15 when 4 x 2), the time with its period hanging at the left, and a note (10).
    float w = Width(), h = Height();
    static std::wstring cachedId;
    static FILETIME cachedWrite{};
    static ULONGLONG cachedAt = 0;
    const ULONGLONG tick = GetTickCount64();
    if (tick - cachedAt >= 1000 || cachedId.empty()) {
        cachedAt = tick;
        const std::wstring path = LegacyDataFolder() + L"\\settings.json";
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) &&
            (info.ftLastWriteTime.dwLowDateTime != cachedWrite.dwLowDateTime ||
             info.ftLastWriteTime.dwHighDateTime != cachedWrite.dwHighDateTime || cachedId.empty())) {
            cachedWrite = info.ftLastWriteTime;
            cachedId = Json::ReadFile(path)["DualClockZone"].String();
            if (cachedId.empty()) cachedId = L"GMT Standard Time";
        } else if (cachedId.empty()) {
            cachedId = L"GMT Standard Time";
        }
    }
    std::wstring id = cachedId;
    DYNAMIC_TIME_ZONE_INFORMATION local{};
    GetDynamicTimeZoneInformation(&local);
    std::wstring here = ZoneName(local.TimeZoneKeyName);
    if (here == local.TimeZoneKeyName) here = L"현재 위치";
    SYSTEMTIME there = now;
    double hours = 0;
    bool known = TimeThere(id, there, hours);
    wchar_t gap[32] = L"";
    if (known) {
        if (hours == std::floor(hours)) swprintf(gap, 32, L"%ls%.0f%ls", hours >= 0 ? L"+" : L"", hours, loc::T(L"시간").c_str());
        else swprintf(gap, 32, L"%ls%.1f%ls", hours >= 0 ? L"+" : L"", hours, loc::T(L"시간").c_str());
    }
    DrawClockHalf(context, scheme, now, h, w, id, here, there, gap);
}

}  // namespace otb
