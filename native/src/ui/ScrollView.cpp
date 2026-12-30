#include "ui/ScrollView.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"

#include <algorithm>

namespace otb {

void ScrollView::Begin(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float at, float contentHeight) {
    view = area;
    offset = at;
    float height = view.bottom - view.top;
    range = contentHeight - height;
    thumb = D2D1_RECT_F{};
    if (bar > 0 && range > 1 && height > 0) {
        track = height;
        float length = std::max(8.5f, height * height / contentHeight);
        float top = view.top + (height - length) * std::clamp(offset / range, 0.f, 1.f);
        thumb = D2D1::RectF(view.right - bar, top, view.right, top + length);
    }

    bool above = range > 1 && offset > 1, below = range > 1 && range - offset > 1;
    layered = false;
    if ((above || below) && height > 0) {
        float feather = Feather() / height;
        D2D1_GRADIENT_STOP stops[4] = {{0, D2D1::ColorF(colour::kBlack, above ? 0.f : 1.f)},
                                       {feather, D2D1::ColorF(colour::kBlack, 1)},
                                       {1 - feather, D2D1::ColorF(colour::kBlack, 1)},
                                       {1, D2D1::ColorF(colour::kBlack, below ? 0.f : 1.f)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> mask;
        if ((collection = gradient::Stops(context, stops, 4)) &&
            SUCCEEDED(context->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, view.top), D2D1::Point2F(0, view.bottom)), collection.Get(), mask.Put()))) {
            D2D1_LAYER_PARAMETERS1 layer = D2D1::LayerParameters1(view, nullptr, D2D1_ANTIALIAS_MODE_ALIASED,
                                                                  D2D1::IdentityMatrix(), 1, mask.Get());
            context->PushLayer(layer, nullptr);
            layered = true;
        }
    }
    if (!layered) context->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_ALIASED);
}

float ScrollView::Feather() const { return std::min(.10f * (view.bottom - view.top), 18.f); }

bool ScrollView::Whole(const D2D1_RECT_F& box) const {
    const float edge = range > 1 ? Feather() : 0;
    return box.top >= view.top + (offset > 1 ? edge : 0) && box.bottom <= view.bottom - (range - offset > 1 ? edge : 0);
}

void ScrollView::End(ID2D1DeviceContext* context) {
    if (layered)
        context->PopLayer();
    else
        context->PopAxisAlignedClip();
    if (thumb.bottom > thumb.top) {
        Com<ID2D1SolidColorBrush> brush;
        if (SUCCEEDED(context->CreateSolidColorBrush(D2D1::ColorF(colour::kScrollThumb, 0x55 / 255.f), brush.Put())))
            context->FillRoundedRectangle(D2D1::RoundedRect(thumb, 2, 2), brush.Get());
    }
}

bool ScrollView::Pointer(UINT message, float x, float y, float& result) {
    if (message == WM_LBUTTONDOWN) {
        if (!(thumb.bottom > thumb.top) || x < thumb.left || x > thumb.right || y < thumb.top || y > thumb.bottom) return false;
        dragging = true;
        grab = y - thumb.top;
        return true;
    }
    if (!dragging) return false;
    if (message == WM_LBUTTONUP) {
        dragging = false;
        return true;
    }
    float travel = track - (thumb.bottom - thumb.top);
    if (message == WM_MOUSEMOVE && travel > 0) result = std::clamp((y - grab - view.top) / travel * range, 0.f, range);
    return true;
}

}  // namespace otb
