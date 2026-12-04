#include "desktop/WidgetTiles.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include <cmath>

namespace otb {
void WidgetTile::DrawBriefing(ID2D1DeviceContext* context, const TileScheme& scheme, const SYSTEMTIME& now) {
    float w = Width(), h = Height();
    const bool reference = ReferenceDesktop();
    Com<ID2D1GradientStopCollection> stops;
    Com<ID2D1LinearGradientBrush> glow;
    const bool night = reference && (now.wHour >= 21 || now.wHour < 5);
    D2D1_GRADIENT_STOP colours[] = {{0, D2D1::ColorF(night ? 0xF598D6 : 0xE9C564)}, {1, D2D1::ColorF(night ? 0x9756E8 : 0x28C7CD)}};
    context->CreateGradientStopCollection(colours, 2, stops.Put());
    if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 14), D2D1::Point2F(0, 48)), stops.Get(), glow.Put());
    const auto badge = reference ? D2D1::Point2F(26, 26) : D2D1::Point2F(34, 32);
    if (glow) context->FillEllipse(D2D1::Ellipse(badge, reference ? 13.f : 17.f, reference ? 13.f : 17.f), glow.Get());
    if (reference) {
        Com<ID2D1SolidColorBrush> white;
        context->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), white.Put());
        if (white) {
            context->PushAxisAlignedClip(D2D1::RectF(badge.x - 8, badge.y - 10, badge.x + 8, badge.y + 3), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(badge.x, badge.y), 6, 6), white.Get());
            context->PopAxisAlignedClip();
            for (int line = 0; line < 3; ++line) {
                float half = 9.f - line * 3, top = badge.y + 3 + line * 4;
                context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(badge.x - half, top, badge.x + half, top + 2), 1, 1), white.Get());
            }
        }
    } else {
        glyphs::Draw(context, "brightness", D2D1::ColorF(0xFFFFFF), badge, 21);
    }
    const wchar_t* heading = reference && (now.wHour >= 21 || now.wHour < 5) ? L"늦은 밤 브리핑입니다" :
                            now.wHour < 12 ? L"아침 브리핑입니다" : now.wHour < 17 ? L"오후 브리핑입니다" : L"저녁 브리핑입니다";
    draw::Label(context, heading, reference ? 18.f : 24.f, DWRITE_FONT_WEIGHT_BOLD, Align::Leading,
                reference ? D2D1::RectF(14, 68, w - 14, 96) : D2D1::RectF(18, 59, w - 18, 94), scheme.ink, false);
    Weather& weather = Weather::Instance();
    weather.Request(host, kRefresh);
    WeatherReport report;
    bool current = weather.Current(report);
    std::wstring body = current ? weather.PlaceName() + L"  " + std::to_wstring(int(std::lround(report.temperature))) + L"° · " + loc::T(report.summary)
                                : loc::T(L"오늘의 날씨와 일정을 확인해 보세요.");
    draw::Label(context, body, reference ? 11.f : 14.f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                reference ? D2D1::RectF(14, 99, w - 14, h - 10) : D2D1::RectF(18, 99, w - 18, h - 37), scheme.ink, true);
    if (reference) {
        return;
    }
    glyphs::Draw(context, "calendar", scheme.muted, D2D1::Point2F(25, h - 22), 15);
    draw::Label(context, loc::Date(now, L"M월 d일 dddd"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(39, h - 35, w - 18, h - 10), scheme.muted, false);
}
}  // namespace otb
