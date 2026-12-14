#include "ui/Material.h"
#include "custom/Look.h"

#include <algorithm>

#include "ui/DockLook.h"
#include "ui/M3Expressive.h"
#include "ui/Style.h"

namespace otb {

namespace {

void Flat(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour, float opacity) {
    Com<ID2D1SolidColorBrush> brush;
    colour.a *= opacity;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

void Outline(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color, float thickness = 1.f) {
    Com<ID2D1SolidColorBrush> line;
    context->CreateSolidColorBrush(color, line.Put());
    if (!line) return;
    float half = thickness * .5f;
    float r = std::max(0.f, std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * .5f) - half);
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(box.left + half, box.top + half, box.right - half, box.bottom - half), r, r),
                                  line.Get(), thickness);
}

}  // namespace

// Pure Material 3 Expressive tonal surfaces (no One UI acrylic / Fluid glass).
void material::GlassEdge(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F edge = sc.outlineVariant;
    edge.a = sc.dark ? 0.55f : 0.72f;
    Outline(context, box, radius, edge, 1.f);
}

void material::GlassPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, bool edge, int level) {
    const auto sc = m3e::Current(style::Dark());
    float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * .5f);
    D2D1_COLOR_F fill = level > 0 ? sc.surfaceContainerHigh : sc.surfaceContainer;
    fill.a = style::PanelBackdrop() ? (sc.dark ? 0.90f : 0.92f) : 0.98f;
    D2D1_COLOR_F stroke = sc.outlineVariant;
    stroke.a = edge ? (sc.dark ? 0.55f : 0.70f) : 0.f;
    m3e::DrawSurface(context, box, r, fill, stroke, edge ? 1.f : 0.f);
}

void material::DockPlate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius) {
    const auto sc = m3e::Current(style::DockDark());
    float own = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * .5f);
    if (dock_look::PaintDock(context, box, own)) {
        if (custom::look.dockOutline) Outline(context, box, own, sc.outlineVariant, 1.f);
        return;
    }
    // M3 Expressive Floating Toolbar container: surfaceContainerHigh pill with crisp tonal outline
    D2D1_COLOR_F fill = sc.surfaceContainerHigh;
    fill.a = style::PanelBackdrop() ? (sc.dark ? 0.92f : 0.94f) : 0.98f;
    D2D1_COLOR_F stroke = sc.outlineVariant;
    stroke.a = custom::look.dockOutline ? 0.85f : (sc.dark ? 0.48f : 0.65f);
    m3e::DrawSurface(context, box, own, fill, stroke, 1.f);
}

void material::Card(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    const auto sc = m3e::Current(style::Dark());
    float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * .5f);
    D2D1_COLOR_F fill = sc.surfaceContainerLow;
    fill.a = (sc.dark ? 0.92f : 0.96f) * opacity;
    D2D1_COLOR_F stroke = sc.outlineVariant;
    stroke.a = (custom::look.panelOutline ? 0.82f : 0.42f) * opacity;
    m3e::DrawSurface(context, box, r, fill, stroke, 1.f);
}

void material::Film(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    const auto sc = m3e::Current(style::Dark());
    float r = std::min(radius, std::min(box.right - box.left, box.bottom - box.top) * .5f);
    Flat(context, box, r, sc.surfaceContainerHighest, opacity);
}

void material::Rim(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float opacity) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F stroke = sc.outlineVariant;
    stroke.a = (sc.dark ? 0.48f : 0.60f) * opacity;
    Outline(context, box, radius, stroke, 1.f);
}

D2D1_COLOR_F material::Wash(float alpha) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F c = sc.secondaryContainer;
    c.a = std::clamp(alpha * 2.2f, 0.f, 1.f);
    return c;
}
D2D1_COLOR_F material::OnFace(float alpha) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F c = sc.primaryContainer;
    c.a = alpha;
    return c;
}
D2D1_COLOR_F material::OnInk(float alpha) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F c = sc.onPrimaryContainer;
    c.a = alpha;
    return c;
}
D2D1_COLOR_F material::Text(float alpha) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F c = sc.onSurface;
    c.a = alpha;
    return c;
}
D2D1_COLOR_F material::Muted(float alpha) {
    const auto sc = m3e::Current(style::Dark());
    D2D1_COLOR_F c = sc.onSurfaceVariant;
    c.a = alpha;
    return c;
}

}  // namespace otb
