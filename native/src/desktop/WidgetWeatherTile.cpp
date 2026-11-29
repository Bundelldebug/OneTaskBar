// The weather tile (C# WeatherTile, 2 x 2) and its symbols (WeatherService.Symbol).
#include <algorithm>
#include <cmath>

#include "desktop/WidgetTiles.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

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
    Symbol(context, known ? &report : nullptr, D2D1::RectF(w - 14 - 48, 14, w - 14, 62), scheme.ink);
    std::wstring temperature = known ? std::to_wstring(int(std::lround(report.temperature))) + L"°" : L"--°";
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
    if (!place.empty()) Label(context, place, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(14, top, 14 + inner, top + placeHeight), scheme.muted, false, true);
}

}  // namespace otb
