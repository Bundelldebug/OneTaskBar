#pragma once
#include "ui/MediaCard.h"
#include "ui/Glyphs.h"
#include "ui/Draw.h"
#include "ui/Loc.h"
#include <array>
#include <cmath>
namespace otb::now_playing {
struct WavePoint { float t, edge, sine, cosine; };
inline const std::array<WavePoint, 65>& WavePoints() {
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
// Radians a second each ribbon runs.
inline double WaveSpeed(int layer) { return 1.8 + layer * .22; }
inline void WaveLayer(ID2D1DeviceContext* context,D2D1_RECT_F shape,D2D1_COLOR_F waveTone,float waveAmount,double activityTime,int layer,
                      Com<ID2D1SolidColorBrush>& brush){
        const float white = .12f + layer * .27f;
        const auto colour = D2D1::ColorF(waveTone.r + (1 - waveTone.r) * white, waveTone.g + (1 - waveTone.g) * white,
                                        waveTone.b + (1 - waveTone.b) * white, .8f * waveAmount);
        if (!brush) context->CreateSolidColorBrush(colour, brush.Put());
        else brush->SetColor(colour);
        if (!brush) return;
        Com<ID2D1PathGeometry> path;
        Com<ID2D1GeometrySink> sink;
        if (FAILED(Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put())) || FAILED(path->Open(sink.Put()))) return;
        sink->BeginFigure(D2D1::Point2F(shape.left, shape.bottom + 1), D2D1_FIGURE_BEGIN_FILLED);
        const float phase = float(activityTime * WaveSpeed(layer) + layer * 1.7);
        const float sine = std::sin(phase), cosine = std::cos(phase);
        for (const auto& point : WavePoints()) {
            const float wave = point.sine * cosine + point.cosine * sine;
            const float high = point.edge * (2.2f + layer * .9f + (wave + 1) * 1.6f) * waveAmount;
            sink->AddLine(D2D1::Point2F(shape.left + (shape.right - shape.left) * point.t, shape.bottom - high));
        }
        sink->AddLine(D2D1::Point2F(shape.right, shape.bottom + 1));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) context->FillGeometry(path.Get(), brush.Get());
}
inline void Wave(ID2D1DeviceContext* context,D2D1_RECT_F shape,D2D1_COLOR_F waveTone,float waveAmount,double activityTime,
                 Com<ID2D1SolidColorBrush> (&waveBrushes)[3]){
    for (int layer = 0; layer < 3; ++layer) WaveLayer(context, shape, waveTone, waveAmount, activityTime, layer, waveBrushes[layer]);
}
// The folded title: its size, and where its line begins and ends in from the capsule's sides.
inline constexpr float kTitleSize = 10, kTitleLeft = 49, kTitleRight = 12;
template<class Spot> void Face(ID2D1DeviceContext* context,D2D1_RECT_F shape,D2D1_COLOR_F ink,ID2D1Bitmap* art,
                               const MediaSession::State& media,Marquee& capsuleTitle,Spot spot){
    const bool small = shape.right - shape.left < 84;
    const float cy = (shape.top + shape.bottom) / 2;
    const float left = small ? (shape.left + shape.right) / 2 - 16 : shape.left + 8;
    const D2D1_RECT_F cover = D2D1::RectF(left, cy - 16, left + 32, cy + 16);
    if (art) {
        draw::Cover(context, art, cover, 16);
    } else {
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(left + 16, cy), 16);
    }
    if (small) {
        capsuleTitle.Rest();
        spot(shape,0);
        return;
    }
    const float middle = (shape.left + shape.right) / 2 + 6;
    const D2D1_RECT_F titleBox = D2D1::RectF(shape.left + kTitleLeft, shape.top + 2, shape.right - kTitleRight, shape.top + 20);
    static const std::wstring fallback = L"미디어";
    const auto& title = media.title.empty() ? fallback : media.title;
    capsuleTitle.Draw(context, title, kTitleSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleBox, ink, true, middle);
    const float keyY = shape.bottom - 13;
    auto button = [&](int id, const char* glyph, float x) {
        const bool allowed = id==1?media.canPrevious:id==2?media.canPlay:media.canNext;
        auto colour = ink;
        if (!allowed) colour.a *= .35f;
        glyphs::Draw(context, glyph, colour, D2D1::Point2F(x, keyY), 14);
        if(allowed)spot(D2D1::RectF(x-14,keyY-10,x+14,keyY+12),id);
    };
    spot(shape,0);
    button(1, "previous", middle - 28);
    button(2, media.playing ? "pause" : "play", middle);
    button(3, "next", std::min(shape.right - 20, middle + 32));
}
}
