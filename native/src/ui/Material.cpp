#include "ui/Material.h"

#include <algorithm>

#include "ui/Style.h"

namespace otb {

namespace {

Com<ID2D1LinearGradientBrush> Gradient(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count, D2D1_POINT_2F from,
                                       D2D1_POINT_2F to, float opacity = 1) {
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    if (FAILED(context->CreateGradientStopCollection(stops, count, collection.Put()))) return brush;
    context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), D2D1::BrushProperties(opacity), collection.Get(),
                                       brush.Put());
    return brush;
}

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

void Flat(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour, float opacity) {
    Com<ID2D1SolidColorBrush> brush;
    colour.a *= opacity;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

void material::GlassPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, bool edge) {
    if (!style::Glass95()) {
        // Before 9.5 (light theme): PanelMaterial.Surface(true, modern: false), black at 30 %, no GlassLens; panels keep
        // the window's #38FFFFFF .7 border, the dock has none.
        float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
        Flat(context, box, r, Argb(77, 0, 0, 0), 1);
        if (!edge) return;
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(Argb(0x38, 255, 255, 255), line.Put());
        auto inside = D2D1::RectF(box.left + .35f, box.top + .35f, box.right - .35f, box.bottom - .35f);
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, r - .35f, r - .35f), line.Get(), .7f);
        return;
    }
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Argb(77, 18, 23, 32), brush.Put());
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    D2D1_GRADIENT_STOP stops[] = {
        {0.f, Argb(150, 255, 255, 255)},
        {.23f, Argb(53, 236, 244, 255)},
        {.62f, Argb(0, 255, 255, 255)},
        {1.f, Argb(30, 90, 112, 146)},
    };
    auto rim = Gradient(context, stops, 4, D2D1::Point2F(box.left + w * .16f, box.top), D2D1::Point2F(box.left + w * .746f, box.bottom));
    if (!rim) return;
    auto inset = D2D1::RectF(box.left + .55f, box.top + .55f, box.right - .55f, box.bottom - .55f);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius - .55f, radius - .55f), rim.Get(), .85f);
}

void material::Card(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    if (!style::Glass95()) {
        // Paint.Button before 9.5: #1CFFFFFF, corners of 18.
        Flat(context, box, std::min({radius, 18.f, (box.bottom - box.top) / 2}), Argb(0x1C, 255, 255, 255), opacity);
        return;
    }
    Film(context, box, radius, opacity);
    Rim(context, box, radius, opacity);
}

void material::Film(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    if (!style::Glass95()) {
        // QuickPanel.Card before 9.5: PanelMaterial.DarkCard.
        Flat(context, box, radius, Argb(0x18, 255, 255, 255), opacity);
        return;
    }
    // Film: (.08, 0) -> (.4, 1): white 30 -> white 8 at .23 -> shade 16 at .58 -> shade 38.
    D2D1_GRADIENT_STOP film[] = {
        {0.f, Argb(30, 255, 255, 255)},
        {.23f, Argb(8, 255, 255, 255)},
        {.58f, Argb(16, 6, 14, 24)},
        {1.f, Argb(38, 5, 12, 20)},
    };
    auto face = Gradient(context, film, 4, D2D1::Point2F(box.left + w * .08f, box.top), D2D1::Point2F(box.left + w * .4f, box.bottom), opacity);
    if (face) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), face.Get());
}

void material::Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    if (!style::Glass95()) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    // Glass95.Edge(dark = true, lit = false): (.12, 0) -> (.84, 1): white 78 -> (221,232,249) 24 at .45 -> black 96.
    D2D1_GRADIENT_STOP edge[] = {
        {0.f, Argb(78, 255, 255, 255)},
        {.45f, Argb(24, 221, 232, 249)},
        {1.f, Argb(96, 0, 0, 0)},
    };
    auto rim = Gradient(context, edge, 3, D2D1::Point2F(box.left + w * .12f, box.top), D2D1::Point2F(box.left + w * .84f, box.bottom), opacity);
    if (!rim) return;
    auto inset = D2D1::RectF(box.left + .325f, box.top + .325f, box.right - .325f, box.bottom - .325f);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius - .325f, radius - .325f), rim.Get(), .65f);
}

D2D1_COLOR_F material::Text(float alpha) {
    // Glass95.Text, before 9.5 PanelMaterial's white.
    return style::Glass95() ? D2D1::ColorF(0xF5 / 255.f, 0xF7 / 255.f, 0xFC / 255.f, alpha) : D2D1::ColorF(1, 1, 1, alpha);
}
D2D1_COLOR_F material::Muted(float alpha) {
    return style::Glass95() ? D2D1::ColorF(0xD1 / 255.f, 0xD9 / 255.f, 0xE7 / 255.f, alpha) : D2D1::ColorF(0xDB / 255.f, 0xE3 / 255.f, 0xDF / 255.f, alpha);
}

}  // namespace otb
