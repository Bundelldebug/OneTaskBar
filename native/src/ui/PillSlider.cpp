#include "ui/PillSlider.h"

#include <algorithm>
#include <string>

#include "core/Com.h"
#include "ui/BudsSymbol.h"
#include <cstring>
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

namespace {
D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
D2D1_COLOR_F ControlWhite() { return Argb(0xFF, 0xF4, 0xF8, 0xF5); }

// PillSlider.DrawValueNumber: the level at the right end of a horizontal slider, dark where the fill covers it.
void ValueNumber(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const D2D1_RECT_F& filled, int value, D2D1_COLOR_F base, const SliderTone* tone = nullptr, bool silent = false) {
    if (!style::ValueNumbers()) return;
    float h = rect.bottom - rect.top, size = std::clamp(h * .25f, 10.f, 16.f);
    // Without sound the bar says so instead of "0".
    std::wstring label = silent ? loc::Say(L"음소거", L"Muted", L"消音", L"静音") : std::to_wstring(std::clamp(value, 0, 100));
    float half = size * .31f * label.size();
    if (silent) half = draw::TextWidth(label, size, DWRITE_FONT_WEIGHT_SEMI_BOLD) / 2;
    float cx = rect.right - std::max(h * .34f, half + 9), cy = rect.top + h / 2;
    D2D1_RECT_F box = D2D1::RectF(cx - std::max(24.f, half + 2), rect.top, cx + std::max(24.f, half + 2), cy * 2 - rect.top);
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(base, brush.Put());
    Text::Draw(context, label, format, box, brush.Get());
    if (filled.right <= filled.left) return;
    context->PushAxisAlignedClip(filled, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    brush->SetColor(tone ? tone->onInk : style::Glass95() ? material::OnInk() : Argb(0xFF, 0x35, 0x41, 0x3B));
    Text::Draw(context, label, format, box, brush.Get());
    context->PopAxisAlignedClip();
}
}  // namespace

static void DrawGlassTrack(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect) {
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

static void DrawGlassThumb(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, auto& tone, float& radius,
    bool& glass) {
    if (tone) {
        Com<ID2D1SolidColorBrush> back;
        context->CreateSolidColorBrush(tone->track, back.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), back.Get());
    } else if (glass) {
        material::Film(context, rect, radius);
    } else {
        // PillSlider before 9.5 (Light, no border): the #3C77817F track.
        Com<ID2D1SolidColorBrush> back;
        context->CreateSolidColorBrush(Argb(0x3C, 0x77, 0x81, 0x7F), back.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), back.Get());
    }
}

void DrawGlassSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, bool optics, bool vertical, const std::wstring& output, const SliderTone* tone,bool allowNumber) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top, radius = std::min(w, h) / 2;
    float cross = vertical ? w : h;
    bool glass = style::Glass95();
    DrawGlassThumb(context, rect, tone, radius, glass);
    Com<ID2D1RoundedRectangleGeometry> track;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, radius, radius), track.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), track.Get()), nullptr);
    float fillWidth = (vertical ? h : w) * std::clamp(value, 0, 100) / 100.f;
    D2D1_RECT_F filled = vertical ? D2D1::RectF(rect.left, rect.bottom - fillWidth, rect.right, rect.bottom)
                                  : D2D1::RectF(rect.left, rect.top, rect.left + fillWidth, rect.bottom);
    float fillRadius = std::min(fillWidth, cross) / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(tone ? tone->fill : glass ? material::OnFace() : ControlWhite(), brush.Put());
    if (fillWidth > 0) context->FillRoundedRectangle(D2D1::RoundedRect(filled, fillRadius, fillRadius), brush.Get());
    if (glass && optics) {
        DrawGlassTrack(context, rect);
    }
    if (glyph) {
        D2D1_POINT_2F centre = vertical ? D2D1::Point2F(rect.left + w / 2, rect.bottom - w * .5f) : D2D1::Point2F(rect.left + h * .5f, rect.top + h / 2);
        float icon = cross * .44f + 2;
        auto mark = [&](const D2D1_COLOR_F& ink) {
            if (!DrawOutputBuds(context, output, ink, centre, icon + 3, std::strcmp(glyph, "mute") == 0))
                glyphs::Draw(context, glyph, ink, centre, icon);
        };
        // wherever the mark sits on the empty track (not only at 0: a low value's fill ends before it) it
        // is white; the filled part over it is drawn below in the fill's ink, so the colour splits at the fill's edge.
        mark(tone ? tone->ink : !(glass && style::Day()) ? Argb(0xFF, 0xFF, 0xFF, 0xFF) : glass ? material::Text() : Argb(0xFF, 0x30, 0x3A, 0x36));
        if (fillWidth > 0) {
            Com<ID2D1RoundedRectangleGeometry> clip;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
            mark(tone ? tone->onInk : glass ? material::OnInk() : Argb(0xFF, 0x35, 0x41, 0x3B));
            context->PopLayer();
        }
    }
    if (allowNumber && !vertical) ValueNumber(context, rect, fillWidth > 0 ? filled : D2D1::RectF(), value, tone ? tone->ink : glass ? material::Text() : ControlWhite(), tone, glyph && !strcmp(glyph, "mute"));
    context->PopLayer();
}

}  // namespace otb

namespace otb {

void DrawClassicSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, const std::wstring& output) {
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
    ValueNumber(context, rect, p > 0 ? filled : D2D1::RectF(), value, ControlWhite(), nullptr, glyph && !strcmp(glyph, "mute"));
    if (!glyph) return;
    D2D1_POINT_2F centre = D2D1::Point2F(rect.left + h / 2, rect.top + h / 2);
    auto mark = [&](const D2D1_COLOR_F& ink) {
        if (!DrawOutputBuds(context, output, ink, centre, h * .44f + 3, std::strcmp(glyph, "mute") == 0))
            glyphs::Draw(context, glyph, ink, centre, h * .44f);
    };
    mark(ControlWhite());
    if (p > 0) {
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
        mark(Argb(0xFF, 0x35, 0x41, 0x3B));
        context->PopLayer();
    }
}

}  // namespace otb
