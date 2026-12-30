#include "desktop/WidgetTiles.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include <cmath>

namespace otb {
void WidgetTile::DrawBriefing(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    float w = Width(), h = Height();
    Com<ID2D1GradientStopCollection> stops;
    Com<ID2D1LinearGradientBrush> glow;
    D2D1_GRADIENT_STOP colours[] = {{0, D2D1::ColorF(colour::kBriefingStart)}, {1, D2D1::ColorF(colour::kBriefingEnd)}};
    stops = gradient::Stops(context, colours, 2);
    if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 14), D2D1::Point2F(0, 48)), stops.Get(), glow.Put());
    if (glow) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(34, 32), 17, 17), glow.Get());
    glyphs::Draw(context, "brightness", D2D1::ColorF(colour::kWhite), D2D1::Point2F(34, 32), 21);
    const wchar_t* heading = now.wHour < 12 ? L"아침 브리핑입니다" : now.wHour < 17 ? L"오후 브리핑입니다" : L"저녁 브리핑입니다";
    draw::Label(context, heading, 24, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, D2D1::RectF(18, 59, w - 18, 94), scheme.ink, false);
    Weather& weather = Weather::Instance();
    weather.Request(host, kRefresh);
    WeatherReport report;
    bool current = weather.Current(report);
    std::wstring body = current ? weather.PlaceName() + L"  " + std::to_wstring(int(std::lround(report.temperature))) + L"° · " + loc::T(report.summary)
                                : loc::T(L"오늘의 날씨와 일정을 확인해 보세요.");
    draw::Label(context, body, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(18, 99, w - 18, h - 37), scheme.ink, true);
    glyphs::Draw(context, "calendar", scheme.muted, D2D1::Point2F(25, h - 22), 15);
    draw::Label(context, loc::Date(now, L"M월 d일 dddd"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(39, h - 35, w - 18, h - 10), scheme.muted, false);
}
}  // namespace otb
