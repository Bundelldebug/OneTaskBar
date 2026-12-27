#include "ui/Material.h"
#include "custom/Look.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "ui/Fluid.h"
#include "ui/FluidLook.h"
#include "ui/DockLook.h"
#include "ui/Readability.h"
#include "ui/Style.h"
#include "ui/TileOptics.h"

namespace otb {

namespace {

// The stops of the rims and faces are the same in every frame, and making them costs more than drawing with them.
struct KeptStops {
    std::vector<D2D1_GRADIENT_STOP> stops;
    Com<ID2D1GradientStopCollection> collection;
};
std::vector<KeptStops> keptStops;
ID2D1Device* stopsDevice = nullptr;  // only compared: another device starts anew
constexpr size_t kMostStops = 48;

Com<ID2D1GradientStopCollection> StopsOf(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    if (device.Get() != stopsDevice) {
        keptStops.clear();
        stopsDevice = device.Get();
    }
    for (const auto& kept : keptStops)
        if (kept.stops.size() == count && std::memcmp(kept.stops.data(), stops, count * sizeof(*stops)) == 0) return kept.collection;
    Com<ID2D1GradientStopCollection> collection;
    if (FAILED(context->CreateGradientStopCollection(stops, count, collection.Put()))) return {};
    if (keptStops.size() >= kMostStops) keptStops.erase(keptStops.begin());
    keptStops.push_back({{stops, stops + count}, collection});
    return collection;
}

Com<ID2D1LinearGradientBrush> Gradient(ID2D1DeviceContext* context, const D2D1_GRADIENT_STOP* stops, UINT32 count, D2D1_POINT_2F from,
                                       D2D1_POINT_2F to, float opacity = 1) {
    Com<ID2D1LinearGradientBrush> brush;
    auto collection = StopsOf(context, stops, count);
    if (!collection) return brush;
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

// A contrast theme: nothing shines through, and a line says where things end.
bool Plain(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float line, float opacity = 1) {
    if (!style::Contrast()) return false;
    const float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
    Flat(context, box, r, D2D1::ColorF(D2D1::ColorF::Black), opacity);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, opacity), brush.Put());
    const auto inside = D2D1::RectF(box.left + line / 2, box.top + line / 2, box.right - line / 2, box.bottom - line / 2);
    if (brush) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, r - line / 2, r - line / 2), brush.Get(), line);
    return true;
}

}  // namespace

void material::Release() {
    keptStops.clear();
    stopsDevice = nullptr;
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
    if (style::Contrast()) {
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), line.Put());
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + .5f, box.top + .5f, box.right - .5f, box.bottom - .5f), radius - .5f, radius - .5f), line.Get(), 1);
        return;
    }
    float w = box.right - box.left;
    D2D1_GRADIENT_STOP stops[] = {
        {0.f, Argb(82, 255, 255, 255)},
        {.23f, Argb(38, 236, 244, 255)},
        {.62f, Argb(0, 255, 255, 255)},
        {1.f, Argb(18, 90, 112, 146)},
    };
    auto rim = Gradient(context, stops, 4, D2D1::Point2F(box.left + w * .16f, box.top), D2D1::Point2F(box.left + w * .746f, box.bottom));
    if (!rim) return;
    auto inset = D2D1::RectF(box.left + .55f, box.top + .55f, box.right - .55f, box.bottom - .55f);
    context->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius - .55f, radius - .55f), rim.Get(), .85f);
}

void material::GlassEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    if (style::Glass95()) LensRim(context, box, radius);
}

void material::GlassPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, bool edge, int level) {
    if (Plain(context, box, radius, 1.5f)) return;
    if (style::Fluid()) {
        // The black membrane with only a faint edge, so that it still reads on a black wallpaper.
        float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2);
        fluid_look::Field(context, box, box, r, fluid_look::FieldAlpha(level));
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, style::Day() ? .75f : .1f), line.Put());
        auto inside = D2D1::RectF(box.left + .4f, box.top + .4f, box.right - .4f, box.bottom - .4f);
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, r - .4f, r - .4f), line.Get(), .8f);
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
        Flat(context, box, r, coloured ? tinted : deep ? Argb(224, 13, 16, 20) : D2D1::ColorF(0, 0, 0, readability::Film(level)), 1);
        if (!edge) return;
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(Argb(0x38, 255, 255, 255), line.Put());
        auto inside = D2D1::RectF(box.left + .35f, box.top + .35f, box.right - .35f, box.bottom - .35f);
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, r - .35f, r - .35f), line.Get(), .7f);
        return;
    }
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(coloured ? tinted : deep ? Argb(224, 13, 16, 20) : D2D1::ColorF(18 / 255.f, 23 / 255.f, 32 / 255.f, readability::Film(level)), brush.Put());
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    LensRim(context, box, radius);
}

namespace {
// the 1 px outline drawn inside a piece's edge.
void Outline(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> line;
    context->CreateSolidColorBrush(color, line.Put());
    if (!line) return;
    float r = std::max(0.f, std::min(radius, std::min(box.right - box.left, box.bottom - box.top) / 2) - .5f);
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + .5f, box.top + .5f, box.right - .5f, box.bottom - .5f), r, r), line.Get(), 1);
}
void DockPlateBody(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius);
}  // namespace

void material::DockPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    if (Plain(context, box, radius, 1.5f)) return;
    DockPlateBody(context, box, radius);
    // DockAppearance.Outline: #66FFFFFF on a dark dock, #48000000 on a light one.
    if (custom::look.dockOutline) Outline(context, box, radius, style::DockDark() ? Argb(0x66, 255, 255, 255) : Argb(0x48, 0, 0, 0));
}

namespace {
void DockPlateBody(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    using namespace material;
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
}  // namespace

void material::Card(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    if (Plain(context, box, radius, 1, opacity)) return;
    // Custom CardOutline: #42FFFFFF around panel cards.
    if (!style::Glass95()) {
        // Paint.Button before 9.5: #1CFFFFFF, corners of 18.
        float r = std::min({radius, 18.f, (box.bottom - box.top) / 2});
        Flat(context, box, r, Argb(0x1C, 255, 255, 255), opacity);
        if (custom::look.panelOutline) Outline(context, box, r, Argb(BYTE(0x42 * opacity), 255, 255, 255));
        return;
    }
    Film(context, box, radius, opacity);
    Rim(context, box, radius, opacity);
    if (custom::look.panelOutline) Outline(context, box, radius, Argb(BYTE(0x42 * opacity), 255, 255, 255));
}

void material::Film(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    if (Plain(context, box, radius, 1, opacity)) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    if (!style::Glass95()) {
        // QuickPanel.Card before 9.5: PanelMaterial.DarkCard.
        Flat(context, box, radius, Argb(0x18, 255, 255, 255), opacity);
        return;
    }
    if (style::Fluid()) {
        Flat(context, box, radius, fluid_look::Card(), opacity);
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
    if (style::Contrast() || !style::Glass95()) return;
    float w = box.right - box.left, h = box.bottom - box.top;
    radius = std::min(radius, std::min(w, h) / 2);
    if (style::Fluid()) {
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, (style::Day() ? .7f : .07f) * opacity), line.Put());
        auto inside = D2D1::RectF(box.left + .325f, box.top + .325f, box.right - .325f, box.bottom - .325f);
        if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(inside, radius - .325f, radius - .325f), line.Get(), .65f);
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

D2D1_COLOR_F material::Wash(float alpha) {
    return style::Day() ? D2D1::ColorF(0x1B1E26, alpha * .55f) : D2D1::ColorF(1, 1, 1, alpha);
}
D2D1_COLOR_F material::OnFace(float alpha) {
    return style::Day() ? D2D1::ColorF(0x15171C, alpha) : D2D1::ColorF(0xF4 / 255.f, 0xF8 / 255.f, 0xF5 / 255.f, alpha);
}
D2D1_COLOR_F material::OnInk(float alpha) {
    return style::Day() ? D2D1::ColorF(1, 1, 1, alpha) : D2D1::ColorF(25 / 255.f, 34 / 255.f, 30 / 255.f, alpha);
}

D2D1_COLOR_F material::Text(float alpha) {
    if (style::Day()) return D2D1::ColorF(0x1B1E26, alpha);
    // Glass95.Text, before 9.5 PanelMaterial's white; PanelMaterial.DarkText in the dark mode.
    if (style::Dark()) return D2D1::ColorF(0xF5 / 255.f, 0xF7 / 255.f, 0xFA / 255.f, alpha);
    return style::Glass95() ? D2D1::ColorF(0xF5 / 255.f, 0xF7 / 255.f, 0xFC / 255.f, alpha) : D2D1::ColorF(1, 1, 1, alpha);
}
D2D1_COLOR_F material::Muted(float alpha) {
    if (style::Contrast()) return D2D1::ColorF(1, 1, 1, alpha);
    if (style::Day()) return D2D1::ColorF(0x565C69, alpha);
    if (style::Dark()) return D2D1::ColorF(0xCD / 255.f, 0xD4 / 255.f, 0xDE / 255.f, alpha);
    return style::Glass95() ? D2D1::ColorF(0xD1 / 255.f, 0xD9 / 255.f, 0xE7 / 255.f, alpha) : D2D1::ColorF(0xDB / 255.f, 0xE3 / 255.f, 0xDF / 255.f, alpha);
}

}  // namespace otb
