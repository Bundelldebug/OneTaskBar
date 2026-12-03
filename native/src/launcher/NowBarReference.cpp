#include "launcher/NowBar.h"

#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"

namespace otb {
void NowBar::RetireReference() {
    for (auto& brush : waveBrushes) brush.Reset();
    referenceDevice.Reset();
}

void NowBar::DrawReference(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, D2D1_COLOR_F ink) {
    const float cy = shape.bottom - 22, left = shape.left + 16;
    const D2D1_RECT_F cover = D2D1::RectF(left, cy - 14, left + 28, cy + 14);
    if (player.Cover()) {
        draw::Cover(context, player.Cover(), cover, 14);
    } else {
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(left + 14, cy), 20);
    }
    const float middle = (shape.left + shape.right) / 2;
    const float halfTitle = std::max(1.f, std::min(middle - (left + 38), shape.right - 16 - middle));
    const D2D1_RECT_F titleBox = D2D1::RectF(middle - halfTitle, shape.top + 2, middle + halfTitle, shape.top + 21);
    const auto title = media.title.empty() ? L"미디어" : media.title;
    if (expanded) capsuleTitle.Rest();
    else if (style::Animations()) capsuleTitle.Draw(context, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleBox, ink, true);
    else {
        capsuleTitle.Rest();
        draw::Label(context, title, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, titleBox, ink, false);
    }
    const float keyY = shape.bottom - 13;
    auto button = [&](int id, const char* glyph, float x) {
        const bool allowed = player.Enabled(id, media);
        auto colour = ink;
        if (!allowed) colour.a *= .35f;
        glyphs::Draw(context, glyph, colour, D2D1::Point2F(x, keyY), 16);
        if (!expanded && allowed) spots.push_back({D2D1::RectF(x - 22, keyY - 10, x + 22, keyY + 12), id});
    };
    if (!expanded) {
        spots.push_back({shape, kCapsule});
        if (MediaCard::CanOpen(media)) spots.push_back({cover, kArt});
    }
    button(kPlay, media.playing ? "pause" : "play", middle);
    button(kNext, "next", std::min(shape.right - 30, middle + 64));
    // The reference has a low, filled ribbon along the pill's floor. Pausing removes every layer immediately.
    if (!media.playing) return;
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (identity.Get() != referenceDevice.Get()) {
        RetireReference();
        referenceDevice = std::move(identity);
    }
    for (int layer = 0; layer < 3; ++layer) {
        const float white = .12f + layer * .27f;
        const auto colour = D2D1::ColorF(waveTone.r + (1 - waveTone.r) * white, waveTone.g + (1 - waveTone.g) * white,
                                        waveTone.b + (1 - waveTone.b) * white, .8f);
        if (!waveBrushes[layer]) context->CreateSolidColorBrush(colour, waveBrushes[layer].Put());
        else waveBrushes[layer]->SetColor(colour);
        if (!waveBrushes[layer]) continue;
        Com<ID2D1PathGeometry> path;
        Com<ID2D1GeometrySink> sink;
        if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) continue;
        sink->BeginFigure(D2D1::Point2F(shape.left, shape.bottom + 1), D2D1_FIGURE_BEGIN_FILLED);
        for (int point = 0; point <= 64; ++point) {
            const float t = point / 64.f;
            const float edge = std::pow(std::max(0.f, std::sin(t * 3.14159265f)), .8f);
            const float wave = float(std::sin(t * 9.5 + activityTime * (1.8 + layer * .22) + layer * 1.7));
            const float high = edge * (1.5f + layer * .7f + (wave + 1) * .8f);
            sink->AddLine(D2D1::Point2F(shape.left + (shape.right - shape.left) * t, shape.bottom - high));
        }
        sink->AddLine(D2D1::Point2F(shape.right, shape.bottom + 1));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) context->FillGeometry(path.Get(), waveBrushes[layer].Get());
    }
}
}  // namespace otb
