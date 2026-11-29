#include "ui/Material.h"

#include <algorithm>

#include "ui/Fluid.h"
#include "ui/DockLook.h"
#include "ui/Style.h"
#include "ui/TileOptics.h"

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

// Glass95.Edge(dark, lit = true): the Fluid rim, lilac in the middle with a warm light toward the far corner.
void FluidEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float thickness, float opacity) {
    D2D1_GRADIENT_STOP stops[] = {
        {0.f, Argb(140, 255, 255, 255)},
        {.45f, Argb(30, 214, 200, 255)},
        {.8f, fluid::Pale(58)},
        {1.f, Argb(110, 255, 255, 255)},
    };
    float w = box.right - box.left;
    auto rim = Gradient(context, stops, 4, D2D1::Point2F(box.left + w * .12f, box.top), D2D1::Point2F(box.left + w * .84f, box.bottom), opacity);
    float half = thickness / 2;
    auto inset = D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half);
    if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius - half, radius - half), rim.Get(), thickness);
}

// A RadialGradientBrush in the box's own units (centre, radius as fractions of its sides).
void Light(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float cx, float cy, float reach, D2D1_COLOR_F colour) {
    D2D1_COLOR_F clear = colour;
    clear.a = 0;
    D2D1_GRADIENT_STOP stops[] = {{0.f, colour}, {1.f, clear}};
    Com<ID2D1GradientStopCollection> collection;
    if (FAILED(context->CreateGradientStopCollection(stops, 2, collection.Put()))) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    Com<ID2D1RadialGradientBrush> brush;
    context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(box.left + w * cx, box.top + h * cy), D2D1::Point2F(), w * reach, h * reach),
                                       collection.Get(), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

// GlassLens's .85 DIP rim of the 9.5 glass (white 150 -> pale 53 -> clear -> shade 30).
static void LensRim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    float w = box.right - box.left;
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

void material::GlassPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, bool edge, int level) {
    if (style::Fluid()) {
        // LiquidGlass.Tint -> Fluid.Tint(dark): thin glass, clear at the top with the glow pooling at the lower right;
        // then FluidLight (a key light upper left, warm light from the lower right) and the Fluid rim.
        float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
        float w = box.right - box.left, h = box.bottom - box.top;
        D2D1_COLOR_F low = fluid::Glow(165);
        if (low.a == 0) low = Argb(90, 40, 44, 66);
        D2D1_GRADIENT_STOP tint[] = {{0.f, Argb(74, 24, 26, 42)}, {.5f, Argb(82, 44, 34, 70)}, {1.f, low}};
        // LiquidGlass.Tint(dark, level): Prism's flat tint, rgb(28,28,30) at 82 + 26 per step, with a .07 white sheen
        // fading out by 60 % of the height.
        auto sheened = [level](float sheen) {
            float a = std::min(235, 82 + 26 * level) / 255.f, whole = a + sheen * (1 - a);
            auto mix = [&](float c) { return (c / 255.f * a + sheen * (1 - a)) / whole; };
            return D2D1::ColorF(mix(28), mix(28), mix(30), whole);
        };
        D2D1_GRADIENT_STOP flat[] = {{0.f, sheened(.07f)}, {.42f, sheened(.021f)}, {.6f, sheened(0)}, {1.f, sheened(0)}};
        auto face = Gradient(context, tint, 3, D2D1::Point2F(box.left + w * .1f, box.top), D2D1::Point2F(box.left + w * .9f, box.bottom));
        if (level > 0) face = Gradient(context, flat, 4, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.left, box.bottom));
        // NotificationStyle.Surface: rgb(18,23,32) at 30 % under the same light and rim.
        D2D1_GRADIENT_STOP even[] = {{0.f, Argb(77, 18, 23, 32)}, {1.f, Argb(77, 18, 23, 32)}};
        if (level < 0) face = Gradient(context, even, 2, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.left, box.bottom));
        if (face) context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), face.Get());
        Light(context, box, r, .12f, -.05f, .95f, Argb(18, 255, 255, 255));
        Light(context, box, r, .92f, 1.08f, 1.05f, fluid::Glow(30));
        FluidEdge(context, box, r, .85f, 1);
        // GlassLens: the liquid bezel inside the .55 inset.
        D2D1_RECT_F lens = D2D1::RectF(box.left + .55f, box.top + .55f, box.right - .55f, box.bottom - .55f);
        Com<ID2D1Factory> factory;
        context->GetFactory(factory.Put());
        Com<ID2D1RoundedRectangleGeometry> shape;
        float lensRadius = std::min(r, std::min(lens.right - lens.left, lens.bottom - lens.top) / 2);
        if (factory && SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(lens, lensRadius, lensRadius), shape.Put()))) {
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), shape.Get()), nullptr);
            if (!style::Light()) optics::LiquidEdge(context, lens, lensRadius);
            context->PopLayer();
        }
        return;
    }
    // PanelMaterial.PanelSurface in the dark colour mode: #0D1014 at 88 % (panels and popups; the light mode keeps the
    // thin dark film). The dock pieces (no edge) keep their own.
    bool deep = style::Dark() && edge;
    D2D1_COLOR_F tinted{};
    bool coloured = edge && dock_look::PanelFill(style::Dark(), tinted);
    if (!style::Glass95()) {
        // Before 9.5: PanelMaterial.Surface(true, modern: false), black at 30 %, no GlassLens; panels keep the window's
        // #38FFFFFF .7 border, the dock has none.
        float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
        Flat(context, box, r, coloured ? tinted : deep ? Argb(224, 13, 16, 20) : Argb(77, 0, 0, 0), 1);
        if (!edge) return;
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(Argb(0x38, 255, 255, 255), line.Put());
        auto inside = D2D1::RectF(box.left + .35f, box.top + .35f, box.right - .35f, box.bottom - .35f);
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, r - .35f, r - .35f), line.Get(), .7f);
        return;
    }
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(coloured ? tinted : deep ? Argb(224, 13, 16, 20) : Argb(77, 18, 23, 32), brush.Put());
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    LensRim(context, box, radius);
}

void material::DockPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    float own = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
    // The user's own background or tuned tint comes before every version's glass.
    if (dock_look::PaintDock(context, box, own)) {
        int mode = dock_look::Mode();
        if (mode == dock_look::Solid || mode == dock_look::Picture) Rim(context, box, own);
        else if (mode == dock_look::Glass && style::Glass95()) LensRim(context, box, own);
        return;
    }
    if (style::Fluid() || style::DockDark()) {
        GlassPlate(context, box, radius, false);
        return;
    }
    float w = box.right - box.left, h = box.bottom - box.top;
    float r = std::min(radius, std::min(w, h) / 2);
    D2D1_GRADIENT_STOP tint[] = {{0.f, Argb(0x4D, 0xDE, 0xE7, 0xED)}, {.42f, Argb(0x4D, 0xC4, 0xD0, 0xD9)}, {1.f, Argb(0x4D, 0xD5, 0xE1, 0xE8)}};
    auto face = Gradient(context, tint, 3, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.left, box.bottom));
    if (face) context->FillRoundedRectangle(D2D1::RoundedRect(box, r, r), face.Get());
    if (style::Glass95()) LensRim(context, box, r);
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
    if (style::Fluid()) {
        // Glass95.FluidFilm: a bright sheen at the top edge, clear through the middle, the glow gathering at the bottom.
        D2D1_GRADIENT_STOP glass[] = {{0.f, Argb(58, 255, 255, 255)}, {.12f, Argb(14, 255, 255, 255)}, {.46f, Argb(0, 255, 255, 255)},
                                      {.84f, fluid::Glow(22)}, {1.f, fluid::Glow(44)}};
        auto pool = Gradient(context, glass, 5, D2D1::Point2F(box.left + w * .05f, box.top), D2D1::Point2F(box.left + w * .55f, box.bottom), opacity);
        if (pool) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), pool.Get());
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
    if (style::Fluid()) {
        FluidEdge(context, box, radius, .65f, opacity);
        return;
    }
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
    // Glass95.Text, before 9.5 PanelMaterial's white; PanelMaterial.DarkText in the dark mode.
    if (style::Dark()) return D2D1::ColorF(0xF5 / 255.f, 0xF7 / 255.f, 0xFA / 255.f, alpha);
    return style::Glass95() ? D2D1::ColorF(0xF5 / 255.f, 0xF7 / 255.f, 0xFC / 255.f, alpha) : D2D1::ColorF(1, 1, 1, alpha);
}
D2D1_COLOR_F material::Muted(float alpha) {
    if (style::Dark()) return D2D1::ColorF(0xCD / 255.f, 0xD4 / 255.f, 0xDE / 255.f, alpha);
    return style::Glass95() ? D2D1::ColorF(0xD1 / 255.f, 0xD9 / 255.f, 0xE7 / 255.f, alpha) : D2D1::ColorF(0xDB / 255.f, 0xE3 / 255.f, 0xDF / 255.f, alpha);
}

}  // namespace otb
