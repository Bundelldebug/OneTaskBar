#include "ui/Shapes.h"

#include <algorithm>
#include <cmath>

namespace otb {

namespace {
constexpr int kSteps = 48;  // fine enough that no facet shows on the largest card

struct Table {
    float cosine[kSteps + 1], sine[kSteps + 1];
    explicit Table(double exponent) {
        const double power = 2 / exponent;
        for (int i = 0; i <= kSteps; ++i) {
            double angle = i * 3.14159265358979 / 2 / kSteps;
            cosine[i] = float(std::pow(std::cos(angle), power));
            sine[i] = float(std::pow(std::sin(angle), power));
        }
        cosine[kSteps] = 0;
        sine[0] = 0;
    }
};
const Table usual(5);

// A quarter of the superellipse around (cx, cy); the order flips on alternate corners so the outline runs clockwise.
void Corner(ID2D1GeometrySink* sink, const Table& table, float cx, float cy, float radius, int sx, int sy, bool fromTop) {
    D2D1_POINT_2F points[kSteps + 1];
    for (int step = 0; step <= kSteps; ++step) {
        int i = fromTop ? kSteps - step : step;
        points[step] = D2D1::Point2F(cx + sx * radius * table.cosine[i], cy + sy * radius * table.sine[i]);
    }
    sink->AddLines(points, kSteps + 1);
}
}  // namespace

Com<ID2D1PathGeometry> Squircle(const D2D1_RECT_F& bounds, float radius, double exponent) {
    const Table table = exponent == 5 ? usual : Table(exponent);
    float width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    radius = std::max(0.f, std::min(radius, std::min(width, height) / 2));
    Com<ID2D1PathGeometry> path;
    if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put()))) return path;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(path->Open(sink.Put()))) return Com<ID2D1PathGeometry>();
    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    sink->BeginFigure(D2D1::Point2F(bounds.left + radius, bounds.top), D2D1_FIGURE_BEGIN_FILLED);
    Corner(sink.Get(), table, bounds.right - radius, bounds.top + radius, radius, 1, -1, true);
    Corner(sink.Get(), table, bounds.right - radius, bounds.bottom - radius, radius, 1, 1, false);
    Corner(sink.Get(), table, bounds.left + radius, bounds.bottom - radius, radius, -1, 1, true);
    Corner(sink.Get(), table, bounds.left + radius, bounds.top + radius, radius, -1, -1, false);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return path;
}

}  // namespace otb
