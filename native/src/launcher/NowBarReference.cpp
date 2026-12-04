#include "launcher/NowBar.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "gfx/Graphics.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"

namespace otb {
namespace {
struct WavePoint { float t, edge, sine, cosine; };
const std::array<WavePoint, 65>& WavePoints() {
    static const auto points = [] {
        std::array<WavePoint, 65> values{};
        for (size_t i = 0; i < values.size(); ++i) {
            const float t = float(i) / 64;
            values[i] = {t, std::pow(std::max(0.f, std::sin(t * 3.14159265f)), .8f), std::sin(t * 9.5f), std::cos(t * 9.5f)};
        }
        return values;
    }();
    return points;
}
}  // namespace
void NowBar::RetireReference() {
    for (auto& brush : waveBrushes) brush.Reset();
    referenceDevice.Reset();
    bodyClip.Reset();
}

void NowBar::DrawReference(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, D2D1_COLOR_F ink) {
    DrawReferenceWave(context, shape);
    const bool small = shape.right - shape.left < 84;
    const float cy = (shape.top + shape.bottom) / 2;
    const float left = small ? (shape.left + shape.right) / 2 - 16 : shape.left + 8;
    const D2D1_RECT_F cover = D2D1::RectF(left, cy - 16, left + 32, cy + 16);
    if (player.Cover()) {
        draw::Cover(context, player.Cover(), cover, 16);
    } else {
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(left + 16, cy), 16);
    }
    if (small) {
        capsuleTitle.Rest();
        if (!expanded) spots.push_back({shape, kCapsule});
        return;
    }
    const float middle = (shape.left + shape.right) / 2 + 6;
    const D2D1_RECT_F titleBox = D2D1::RectF(shape.left + 49, shape.top + 2, shape.right - 12, shape.top + 20);
    static const std::wstring fallback = L"미디어";
    const auto& title = media.title.empty() ? fallback : media.title;
    capsuleTitle.Draw(context, title, 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleBox, ink, true, middle);
    const float keyY = shape.bottom - 13;
    auto button = [&](int id, const char* glyph, float x) {
        const bool allowed = player.Enabled(id, media);
        auto colour = ink;
        if (!allowed) colour.a *= .35f;
        glyphs::Draw(context, glyph, colour, D2D1::Point2F(x, keyY), 14);
        if (!expanded && allowed) spots.push_back({D2D1::RectF(x - 14, keyY - 10, x + 14, keyY + 12), id});
    };
    if (!expanded) {
        spots.push_back({shape, kCapsule});
    }
    button(kPrevious, "previous", middle - 28);
    button(kPlay, media.playing ? "pause" : "play", middle);
    button(kNext, "next", std::min(shape.right - 20, middle + 32));
}

void NowBar::DrawReferenceWave(ID2D1DeviceContext* context, const D2D1_RECT_F& shape) {
    // The ribbon settles into the floor as playback pauses; draw it behind the evenly inset circular cover.
    if (waveAmount <= 0) return;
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
                                        waveTone.b + (1 - waveTone.b) * white, .8f * waveAmount);
        if (!waveBrushes[layer]) context->CreateSolidColorBrush(colour, waveBrushes[layer].Put());
        else waveBrushes[layer]->SetColor(colour);
        if (!waveBrushes[layer]) continue;
        Com<ID2D1PathGeometry> path;
        Com<ID2D1GeometrySink> sink;
        if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) continue;
        sink->BeginFigure(D2D1::Point2F(shape.left, shape.bottom + 1), D2D1_FIGURE_BEGIN_FILLED);
        const float phase = float(activityTime * (1.8 + layer * .22) + layer * 1.7);
        const float sine = std::sin(phase), cosine = std::cos(phase);
        for (const auto& point : WavePoints()) {
            const float wave = point.sine * cosine + point.cosine * sine;
            const float high = point.edge * (2.2f + layer * .9f + (wave + 1) * 1.6f) * waveAmount;
            sink->AddLine(D2D1::Point2F(shape.left + (shape.right - shape.left) * point.t, shape.bottom - high));
        }
        sink->AddLine(D2D1::Point2F(shape.right, shape.bottom + 1));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) context->FillGeometry(path.Get(), waveBrushes[layer].Get());
    }
}
}  // namespace otb
