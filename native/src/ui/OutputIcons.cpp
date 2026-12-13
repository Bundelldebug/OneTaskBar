#include "ui/OutputIcons.h"
#include "ui/Glyphs.h"
#include <map>
#include <algorithm>

namespace otb::output_icons {
namespace {
Com<ID2D1SolidColorBrush> brush;
Com<ID2D1StrokeStyle> round;
std::map<std::string, Com<ID2D1PathGeometry>> paths;
ID2D1Device* device = nullptr;
const char* Shape(const std::string& kind) {
    if (kind == "output-earphones")
        return "M7,4 C1,4 2,12 7,12 C12,12 12,4 7,4 Z M17,4 C11,4 12,12 17,12 C22,12 22,4 17,4 Z M7,12 L7,18 Q7,22 12,22 Q17,22 17,18 L17,12";
    if (kind == "output-headphones")
        return "M3,15 L3,11 C3,-1 21,-1 21,11 L21,15 M4,12 Q2,12 2,14 L2,19 Q2,21 4,21 L6,21 L6,12 Z M18,12 L18,21 L20,21 Q22,21 22,19 L22,14 Q22,12 20,12 Z";
    if (kind == "output-airpods")
        return "M7,3 C1,2 1,10 7,10 L7,21 Q7,23 9,22 L9,9 C13,7 11,3 7,3 Z M17,3 C23,2 23,10 17,10 L17,21 Q17,23 15,22 L15,9 C11,7 13,3 17,3 Z M4,5 L4,7 M20,5 L20,7";
    if (kind == "output-airpods-short")
        return "M7,3 C1,2 1,11 7,11 L7,19 Q7,21 10,20 L10,10 C14,7 12,3 7,3 Z M17,3 C23,2 23,11 17,11 L17,19 Q17,21 14,20 L14,10 C10,7 12,3 17,3 Z M4,5 L4,8 M20,5 L20,8";
    if (kind == "output-airpods-pro")
        return "M6,5 Q1,4 2,10 Q4,13 7,11 L7,19 Q7,21 10,20 L10,9 Q12,5 8,4 Z M18,5 Q23,4 22,10 Q20,13 17,11 L17,19 Q17,21 14,20 L14,9 Q12,5 16,4 Z M3,6 L2,9 M21,6 L22,9";
    if (kind == "output-airpods-max")
        return "M3,12 L3,8 C3,-1 21,-1 21,8 L21,12 M6,3 Q12,6 18,3 M5,10 Q1,10 1,14 L1,18 Q1,22 5,22 Q9,22 9,18 L9,14 Q9,10 5,10 Z M19,10 Q15,10 15,14 L15,18 Q15,22 19,22 Q23,22 23,18 L23,14 Q23,10 19,10 Z M5,12 L5,20 M19,12 L19,20";
    if (kind == "output-speakers")
        return "M6,2 L18,2 L18,22 L6,22 Z M10,6 L14,6";
    if (kind == "output-bookshelf" || kind == "output-monitor-speakers" || kind == "output-m60")
        return "M5,2 L19,2 L19,22 L5,22 Z";
    if (kind == "output-bookshelf-sloped")
        return "M7,2 L20,2 L17,22 L4,22 Z";
    if (kind == "output-g2000")
        return "M8,3 L16,3 L20,8 L20,22 L4,22 L4,8 Z M5,20 L19,20";
    if (kind == "output-pebble-nova")
        return "M12,1 C2,1 2,16 12,16 C22,16 22,1 12,1 Z M12,16 L12,22 M7,23 L17,23";
    if (kind.rfind("output-pebble", 0) == 0)
        return "M12,3 C0,3 0,20 12,20 C24,20 24,3 12,3 Z M7,22 L17,22";
    if (kind == "output-dac" || kind == "output-fiio-k11")
        return "M3,6 L21,6 Q23,6 23,8 L23,18 Q23,20 21,20 L3,20 Q1,20 1,18 L1,8 Q1,6 3,6 Z M3,6 L6,3 L19,3 L23,7 M4,10 L10,10 L10,15 L4,15 Z";
    if (kind == "output-zen-dac")
        return "M4,5 Q12,3 20,5 L23,9 L22,18 Q12,21 2,18 L1,9 Z M4,12 L9,12 M4,15 L7,15";
    return nullptr;
}
}

void Release() {
    paths.clear();
    brush.Reset();
    round.Reset();
    device = nullptr;
}
size_t CachedPaths() { return paths.size(); }

void Slash(ID2D1DeviceContext* context, D2D1_COLOR_F ink, D2D1_POINT_2F center, float size) {
    if (size <= 2)
        return;
    if (device != Graphics::Instance().D2D()) {
        Release();
        device = Graphics::Instance().D2D();
    }
    if (!brush && FAILED(context->CreateSolidColorBrush(ink, brush.Put())))
        return;
    brush->SetColor(ink);
    float radius = (size - 2) * .43f;
    context->DrawLine(D2D1::Point2F(center.x - radius, center.y + radius), D2D1::Point2F(center.x + radius, center.y - radius),
                       brush.Get(), std::max(1.35f, (size - 2) * .075f), round.Get());
}

static bool DrawOutputSymbol(ID2D1DeviceContext*& context, const std::string& kind) {
    auto circle = [&](float x, float y, float r) { context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), brush.Get(), 1.25f); };
    if (kind == "output-speakers" || kind == "output-bookshelf" || kind == "output-bookshelf-sloped" || kind == "output-monitor-speakers" || kind == "output-m60" || kind == "output-g2000") {
        float y = kind == "output-m60" ? 14.f : 15.f;
        circle(12, y, 4.f);
        if (kind != "output-speakers" && kind != "output-g2000") {
            circle(12, 6.5f, kind == "output-monitor-speakers" ? 2.f : 1.2f);
        }
    } else if (kind.rfind("output-pebble", 0) == 0) {
        bool nova = kind == "output-pebble-nova";
        circle(12, nova ? 7.5f : 10.5f, nova ? 4.6f : 5.f);
        if (kind == "output-pebble-rgb" || kind == "output-pebble-x" || kind == "output-pebble-x-plus") {
            circle(12, 11.5f, 7.f);
        }
    } else if (kind == "output-dac" || kind == "output-fiio-k11" || kind == "output-zen-dac") {
        circle(17, 13, kind == "output-zen-dac" ? 3.8f : 3.1f);
        circle(5, 18, .55f);
    }
    return true;
}

bool Draw(ID2D1DeviceContext* context, const std::string& kind, D2D1_COLOR_F ink) {
    if (kind.rfind("output-", 0) != 0)
        return false;
    const char* shape = Shape(kind);
    if (!shape)
        return false;
    if (device != Graphics::Instance().D2D()) {
        Release();
        device = Graphics::Instance().D2D();
    }
    if (!brush && FAILED(context->CreateSolidColorBrush(ink, brush.Put())))
        return false;
    if (!round) {
        auto properties = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                     D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_SOLID, 0);
        Graphics::Instance().D2DFactory()->CreateStrokeStyle(properties, nullptr, 0, round.Put());
    }
    brush->SetColor(ink);
    auto found = paths.find(shape);
    if (found == paths.end())
        found = paths.emplace(shape, glyphs::Path(shape)).first;
    if (found->second)
        context->DrawGeometry(found->second.Get(), brush.Get(), 1.45f, round.Get());
    return DrawOutputSymbol(context, kind);
}
}
