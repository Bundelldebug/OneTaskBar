// The weather tile (C# WeatherTile, 2 x 2) and its symbols (WeatherService.Symbol).
#include <algorithm>
#include <cmath>

#include "desktop/WidgetTiles.h"
#include "gfx/Colours.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

namespace {
// the place name in a colour that stands out on the card (the muted grey was hard to see): a soft blue on dark
// cards, a deeper one on light cards, the card's own ink on tinted (one-colour) tiles.
D2D1_COLOR_F PlaceInk(const TileScheme& scheme) {
    if (scheme.monochrome) return scheme.ink;
    bool darkCard = scheme.surface.r + scheme.surface.g + scheme.surface.b < 1.5f;
    return darkCard ? D2D1::ColorF(colour::kWidgetRainPale) : D2D1::ColorF(colour::kWidgetRain);
}
}  // namespace


using draw::Label;
using draw::TextHeight;

namespace {

const char* kCloud = "M7,19 A5,5 0 0 1 6,9.1 A7,7 0 0 1 19.5,10 A4.5,4.5 0 0 1 19,19 Z";

// The symbol stretched uniformly into `box` (a Path with Stretch=Uniform) and filled.
void Symbol(ID2D1DeviceContext* context, const WeatherReport* report, const D2D1_RECT_F& box, D2D1_COLOR_F color) {
    std::string data;
    if (!report || (report->code >= 3 && report->code < 51)) data = kCloud;
    else if (report->code >= 51) data = std::string(kCloud) + " M8,21 L7,24 M13,21 L12,24 M18,21 L17,24";
    else if (report->day) data = "M12,6 A6,6 0 1 1 11.99,6 Z";
    else data = "M16,2 A10,10 0 1 0 22,17 A10,10 0 0 1 16,2 Z";
    auto path = glyphs::Path(data.c_str());
    if (!path) return;
    D2D1_RECT_F bounds;
    if (FAILED(path->GetBounds(nullptr, &bounds)) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
    float bw = bounds.right - bounds.left, bh = bounds.bottom - bounds.top, w = box.right - box.left, h = box.bottom - box.top;
    float scale = std::min(w / bw, h / bh);
    float x = box.left + (w - bw * scale) / 2 - bounds.left * scale, y = box.top + (h - bh * scale) / 2 - bounds.top * scale;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(x, y) * before);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillGeometry(path.Get(), brush.Get());
    context->SetTransform(before);
}

}  // namespace

void WidgetTile::DrawWeather(ID2D1DeviceContext* context, const TileScheme& scheme) {
    // WeatherTile 2 x 2: the symbol (48) 14 in from the top right; at the bottom left (margin 14) the temperature (32
    // semibold), the summary (13, wrapped; 2 above, 4 below) and the place (12, faint).
    Weather& weather = Weather::Instance();
    weather.Request(host, kRefresh);
    WeatherReport report;
    bool known = weather.Current(report);
    float w = Width(), h = Height(), inner = w - 28;
    std::wstring temperature = known ? std::to_wstring(int(std::lround(report.temperature))) + L"°" : L"--°";
    if (rows == 1) {
        // 1 x 1: the symbol (29) over the temperature (23); 2 x 1: the symbol (34) in a 62 column, then the temperature
        // (27) over the summary.
        std::wstring brief = known ? report.summary : !weather.Problem().empty() ? weather.Problem() : L"";
        if (columns == 1) {
            float tall = TextHeight(temperature, 23, DWRITE_FONT_WEIGHT_SEMI_BOLD, inner, 60), top = (h - 29 - tall) / 2;
            Symbol(context, known ? &report : nullptr, D2D1::RectF(w / 2 - 14.5f, top, w / 2 + 14.5f, top + 29), scheme.ink);
            Label(context, temperature, 23, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(0, top + 29, w, top + 29 + tall), scheme.ink, false, true);
            return;
        }
        Symbol(context, known ? &report : nullptr, D2D1::RectF(14, h / 2 - 17, 48, h / 2 + 17), scheme.ink);
        float tall = TextHeight(temperature, 27, DWRITE_FONT_WEIGHT_SEMI_BOLD, inner, 60), under = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_NORMAL, inner, 40);
        float top = (h - tall - under) / 2;
        Label(context, temperature, 27, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(62, top, w - 10, top + tall), scheme.ink, false, true);
        Label(context, brief, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(62, top + tall, w - 10, top + tall + under), scheme.ink, false, true);
        return;
    }
    Symbol(context, known ? &report : nullptr, D2D1::RectF(w - 14 - 48, 14, w - 14, 62), scheme.ink);
    std::wstring problem = weather.Problem();
    std::wstring summary = known ? report.summary : !problem.empty() ? problem : weather.Configured() ? L"날씨를 불러오는 중입니다" : L"설정에서 위치를 입력하세요";
    std::wstring place = weather.PlaceName();
    float temperatureHeight = TextHeight(temperature, 32, DWRITE_FONT_WEIGHT_SEMI_BOLD, inner, 80);
    float summaryHeight = TextHeight(summary, 13, DWRITE_FONT_WEIGHT_NORMAL, inner, h);
    float placeHeight = place.empty() ? 0 : TextHeight(place, 12, DWRITE_FONT_WEIGHT_NORMAL, inner, 40);
    float bottom = h - 14, top = bottom - placeHeight - 4 - summaryHeight - 2 - temperatureHeight;
    Label(context, temperature, 32, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(14, top, 14 + inner, top + temperatureHeight), scheme.ink, false, true);
    top += temperatureHeight + 2;
    Label(context, summary, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(14, top, 14 + inner, top + summaryHeight), scheme.ink, true, true);
    top += summaryHeight + 4;
    if (!place.empty()) Label(context, place, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(14, top, 14 + inner, top + placeHeight), PlaceInk(scheme), false, true);
}

}  // namespace otb
