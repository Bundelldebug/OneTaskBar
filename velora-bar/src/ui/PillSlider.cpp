#include "ui/PillSlider.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "core/Com.h"
#include "ui/BudsSymbol.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/M3Expressive.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {

namespace {

void ValueNumber(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const D2D1_RECT_F& filled, int value, D2D1_COLOR_F base, const SliderTone* tone = nullptr) {
    if (!style::ValueNumbers()) return;
    const auto sc = m3e::Current(style::Dark());
    float h = rect.bottom - rect.top, size = std::clamp(h * .25f, 10.f, 16.f);
    std::wstring label = std::to_wstring(std::clamp(value, 0, 100));
    float half = size * .31f * label.size();
    float cx = rect.right - std::max(h * .34f, half + 9), cy = rect.top + h / 2;
    D2D1_RECT_F box = D2D1::RectF(cx - 24, rect.top, cx + 24, cy * 2 - rect.top);
    auto* format = Text::Message(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(base, brush.Put());
    Text::Draw(context, label, format, box, brush.Get());
    if (filled.right <= filled.left) return;
    context->PushAxisAlignedClip(filled, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    brush->SetColor(tone ? tone->onInk : sc.onPrimary);
    Text::Draw(context, label, format, box, brush.Get());
    context->PopAxisAlignedClip();
}

}  // namespace

void DrawGlassSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, bool optics, bool vertical, const std::wstring& output, const SliderTone* tone, bool allowNumber) {
    (void)optics;
    const auto sc = m3e::Current(style::Dark());
    const float w = rect.right - rect.left, h = rect.bottom - rect.top;
    const float radius = std::min(w, h) * 0.5f;
    const float cross = vertical ? w : h;
    const float ratio = std::clamp(value, 0, 100) / 100.f;

    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(tone ? tone->track : sc.surfaceContainerHighest, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());

    Com<ID2D1RoundedRectangleGeometry> track;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, radius, radius), track.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), track.Get()), nullptr);

    float fillSpan = (vertical ? h : w) * ratio;
    D2D1_RECT_F filled = vertical ? D2D1::RectF(rect.left, rect.bottom - fillSpan, rect.right, rect.bottom)
                                  : D2D1::RectF(rect.left, rect.top, rect.left + fillSpan, rect.bottom);
    float fillRadius = std::min(fillSpan, cross) * 0.5f;
    if (brush) {
        brush->SetColor(tone ? tone->fill : sc.primary);
        if (fillSpan > 0.5f) context->FillRoundedRectangle(D2D1::RoundedRect(filled, fillRadius, fillRadius), brush.Get());
        // M3 Expressive end-stop indicator dot on inactive track
        if (!vertical && fillSpan < w - 16.f) {
            brush->SetColor(sc.primary);
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rect.right - 8.f, rect.top + h * 0.5f), 2.2f, 2.2f), brush.Get());
        }
        // M3 Expressive vertical handle bar at the active boundary (clear of leading icon)
        if (!vertical && fillSpan >= h + 8.f && fillSpan <= w - 4.f) {
            brush->SetColor(sc.onPrimary);
            context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(filled.right - 7.f, rect.top + h * 0.22f, filled.right - 3.5f, rect.bottom - h * 0.22f), 1.75f, 1.75f), brush.Get());
        }
    }
    if (glyph) {
        D2D1_POINT_2F centre = vertical ? D2D1::Point2F(rect.left + w / 2, rect.bottom - w * .5f) : D2D1::Point2F(rect.left + h * .5f, rect.top + h / 2);
        float icon = cross * .44f + 2;
        auto mark = [&](const D2D1_COLOR_F& ink) {
            if (!DrawOutputBuds(context, output, ink, centre, icon + 3, std::strcmp(glyph, "mute") == 0))
                glyphs::Draw(context, glyph, ink, centre, icon);
        };
        mark(tone ? tone->ink : sc.onSurface);
        if (fillSpan > 0.5f) {
            Com<ID2D1RoundedRectangleGeometry> clip;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
            mark(tone ? tone->onInk : sc.onPrimary);
            context->PopLayer();
        }
    }
    if (allowNumber && !vertical) ValueNumber(context, rect, fillSpan > 0.5f ? filled : D2D1::RectF(), value, tone ? tone->ink : sc.onSurface, tone);
    context->PopLayer();
}

void DrawClassicSlider(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, int value, const char* glyph, const std::wstring& output) {
    DrawGlassSlider(context, rect, value, glyph, false, false, output, nullptr, true);
}

}  // namespace otb
