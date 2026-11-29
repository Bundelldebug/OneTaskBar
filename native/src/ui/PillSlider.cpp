#include "ui/PillSlider.h"

#include <algorithm>
#include <string>

#include "core/Com.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

namespace {
D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
D2D1_COLOR_F ControlWhite() { return Argb(0xFF, 0xF4, 0xF8, 0xF5); }
}  // namespace

void DrawGlassSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top, radius = h / 2;
    bool glass = style::Glass95();
    if (glass) {
        material::Film(context, rect, radius);
    } else {
        // PillSlider before 9.5 (Light, no border): the #3C77817F track.
        Com<ID2D1SolidColorBrush> back;
        context->CreateSolidColorBrush(Argb(0x3C, 0x77, 0x81, 0x7F), back.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), back.Get());
    }
    Com<ID2D1RoundedRectangleGeometry> track;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, radius, radius), track.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), track.Get()), nullptr);
    float fillWidth = w * std::clamp(value, 0, 100) / 100.f;
    D2D1_RECT_F filled = D2D1::RectF(rect.left, rect.top, rect.left + fillWidth, rect.bottom);
    float fillRadius = std::min(fillWidth, h) / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(ControlWhite(), brush.Put());
    if (fillWidth > 0) context->FillRoundedRectangle(D2D1::RoundedRect(filled, fillRadius, fillRadius), brush.Get());
    if (glass) {
        // GlassOptics.Draw(strong: false), light theme: a shade at the bottom and the .65 rim.
        D2D1_RECT_F box = draw::Inset(rect, .65f, .65f);
        D2D1_GRADIENT_STOP depthStops[] = {{0.f, Argb(0, 0, 0, 0)}, {.64f, Argb(0, 0, 0, 0)}, {1.f, Argb(19, 8, 16, 27)}};
        Com<ID2D1GradientStopCollection> depthCollection;
        Com<ID2D1LinearGradientBrush> depth;
        context->CreateGradientStopCollection(depthStops, 3, depthCollection.Put());
        if (depthCollection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.bottom)), depthCollection.Get(), depth.Put());
        if (depth) context->FillRectangle(box, depth.Get());
        D2D1_GRADIENT_STOP rimStops[] = {{0.f, Argb(180, 255, 255, 255)}, {.18f, Argb(92, 234, 245, 255)}, {.52f, Argb(12, 215, 231, 250)}, {1.f, Argb(58, 84, 108, 142)}};
        Com<ID2D1GradientStopCollection> rimCollection;
        Com<ID2D1LinearGradientBrush> rim;
        context->CreateGradientStopCollection(rimStops, 4, rimCollection.Put());
        float bw = box.right - box.left, bh = box.bottom - box.top;
        if (rimCollection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left + bw * .18f, box.top), D2D1::Point2F(box.left + bw * .78f, box.bottom)),
                                               rimCollection.Get(), rim.Put());
        float r = std::min(bw, bh) / 2;
        if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(box, r, r), rim.Get(), .65f);
    }
    if (glyph) {
        D2D1_POINT_2F centre = D2D1::Point2F(rect.left + h * .5f, rect.top + h / 2);
        float icon = h * .44f + 2;
        glyphs::Draw(context, glyph, glass ? material::Text() : Argb(0xFF, 0x30, 0x3A, 0x36), centre, icon);
        if (fillWidth > 0) {
            Com<ID2D1RoundedRectangleGeometry> clip;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
            glyphs::Draw(context, glyph, Argb(0xFF, 0x35, 0x41, 0x3B), centre, icon);
            context->PopLayer();
        }
    }
    context->PopLayer();
}

}  // namespace otb

namespace otb {

void DrawClassicSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top, radius = h / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Argb(0x26, 0, 0, 0), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
    brush->SetColor(Argb(0x28, 0x8B, 0x96, 0x92));
    context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get(), .7f);
    // PillSlider.CapsuleFillBounds: a dot growing to a full circle up to 10, then a capsule to the far end.
    float p = float(std::clamp(value, 0, 100)), diameter = std::min(w, h), dot = diameter * p / 10;
    D2D1_RECT_F filled = p < 10 ? D2D1::RectF(rect.left + (diameter - dot) / 2, rect.top + (h - dot) / 2, rect.left + (diameter + dot) / 2, rect.top + (h + dot) / 2)
                                : D2D1::RectF(rect.left, rect.top, rect.left + diameter + (w - diameter) * (p - 10) / 90, rect.bottom);
    float fillRadius = std::min(filled.right - filled.left, filled.bottom - filled.top) / 2;
    brush->SetColor(ControlWhite());
    if (p > 0) context->FillRoundedRectangle(D2D1::RoundedRect(filled, fillRadius, fillRadius), brush.Get());
    if (!glyph) return;
    D2D1_POINT_2F centre = D2D1::Point2F(rect.left + h / 2, rect.top + h / 2);
    glyphs::Draw(context, glyph, ControlWhite(), centre, h * .44f);
    if (p > 0) {
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
        glyphs::Draw(context, glyph, Argb(0xFF, 0x35, 0x41, 0x3B), centre, h * .44f);
        context->PopLayer();
    }
}

}  // namespace otb
