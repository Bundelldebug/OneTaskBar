#include "ui/WaveReel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "ui/NowPlayingFace.h"

namespace otb {
namespace {
constexpr double kRound = 6.283185307179586;
constexpr int kFilledAStep = 9;       // rows drawn in one step, so that no step takes long
constexpr int kTallest = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
constexpr float kCrest = 8.2f;        // DIP: 7.2 of the highest ribbon and the edge
constexpr int kMostBytes = 32 << 20;  // of the three strips; a larger capsule goes on drawing, as often
}  // namespace

int WavePictures(int layer, double rate) { return int(std::lround(kRound / now_playing::WaveSpeed(layer) * rate)); }

int WavePicture(int layer, double rate, double time) {
    const int count = WavePictures(layer, rate);
    const double turns = time * now_playing::WaveSpeed(layer) / kRound;
    return int((turns - std::floor(turns)) * count) % count;
}

void WaveReel::Close() {
    strips.Close();
    shape = {};
    filled = 0;
}

void WaveReel::Fill(int from, int to) {
    const float width = shape.right - shape.left;
    for (int layer = 0; layer < kLayers; ++layer) {
        const int count = WavePictures(layer, rate), last = std::min(to, count);
        if (from >= last) continue;
        const RECT part{0, from * cell, LONG(std::ceil(width * scale)) + 1, last * cell};
        strips.Draw(layer, part, [&](ID2D1DeviceContext* context) {
            Com<ID2D1SolidColorBrush> brush;
            for (int row = from; row < last; ++row) {
                // The strip begins on a whole pixel; the ribbon keeps its place between pixels.
                const float left = shape.left - std::floor(shape.left * scale) / scale;
                const float foot = shape.bottom - float(top) / scale + float(row * cell) / scale;
                const auto area = D2D1::RectF(0, float(row * cell) / scale, float(part.right) / scale, float((row + 1) * cell) / scale);
                context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
                const double time = double(row) / count * kRound / now_playing::WaveSpeed(layer);
                now_playing::WaveLayer(context, D2D1::RectF(left, foot - 44, left + width, foot), tone, 1, time, layer, brush);
                context->PopAxisAlignedClip();
            }
        });
    }
}

bool WaveReel::Step(Surface& host, const D2D1_RECT_F& next, float round, const D2D1_COLOR_F& colour, double time) {
    const double wanted = FrameClock::Instance().Rate();
    if (!strips.Made() || rate != wanted || scale != host.Scale() || corner != round || std::memcmp(&shape, &next, sizeof(shape)) || std::memcmp(&tone, &colour, sizeof(tone))) {
        strips.Show(false);
        scale = host.Scale();
        shape = next;
        corner = round;
        tone = colour;
        filled = 0;
        cell = int(std::ceil(kCrest * scale)) + 1;
        const int width = int(std::ceil((shape.right - shape.left) * scale)) + 1, left = int(std::floor(shape.left * scale));
        const int foot = int(std::ceil(shape.bottom * scale));
        top = foot - cell;
        // Dynamically cap the reel sample rate on high-refresh/HiDPI/wide capsules so the wave stays on the
        // DirectComposition sprite strip within kMostBytes/kTallest instead of falling back to full-window repaints.
        const int maxRows = std::min(kTallest / std::max(1, cell), (kMostBytes / 4) / std::max(1, width * cell * kLayers));
        double maxPeriod = 0;
        for (int layer = 0; layer < kLayers; ++layer) maxPeriod = std::max(maxPeriod, kRound / now_playing::WaveSpeed(layer));
        const double maxSafeRate = maxPeriod > 0 ? std::floor(double(maxRows) / maxPeriod) : wanted;
        rate = std::min(wanted, maxSafeRate);
        if (rate < 24.0) return false;
        rows = 0;
        for (int layer = 0; layer < kLayers; ++layer) rows = std::max(rows, WavePictures(layer, rate));
        if (rows <= 0 || rows * cell > kTallest || width * rows * cell * kLayers > kMostBytes / 4 || !strips.Make(host, width, rows * cell, kLayers)) return false;
        Com<ID2D1RoundedRectangleGeometry> body;
        const auto pixels = D2D1::RectF(shape.left * scale, shape.top * scale, shape.right * scale, shape.bottom * scale);
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(pixels, corner * scale, corner * scale), body.Put());
        strips.Window({left, top, left + width, foot}, body.Get());
    }
    if (filled < rows) {
        Fill(filled, filled + kFilledAStep);
        filled = std::min(rows, filled + kFilledAStep);
        if (filled < rows) return false;
    }
    for (int layer = 0; layer < kLayers; ++layer) strips.Move(layer, 0, -float(WavePicture(layer, rate, time) * cell));
    strips.Show(true);
    return true;
}

}  // namespace otb
