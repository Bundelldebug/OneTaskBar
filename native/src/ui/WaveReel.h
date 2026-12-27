#pragma once
#include <string>

#include "gfx/Sprite.h"

namespace otb {
class Surface;

// The media wave over a capsule's foot as pictures drawn once. Each of its three ribbons comes round after about three
// seconds; every step of that is one picture of a strip, and playing is moving the strips. While the strips are being
// drawn (some pictures a frame) the capsule draws the wave itself.
class WaveReel {
public:
    // One step: true when the reel shows the wave for `time`, false when the capsule has to draw it.
    bool Step(Surface& host, const D2D1_RECT_F& shape, float corner, const D2D1_COLOR_F& tone, double time);
    void Hide() { strips.Show(false); }
    bool Shown() const { return strips.Shown(); }
    void Close();

private:
    // Steps a second the pictures are made for: what the wave was drawn at before.
    static constexpr double kRate = 38;
    static constexpr int kLayers = 3;
    void Fill(int from, int to);

    Sprite strips;
    D2D1_RECT_F shape{};
    D2D1_COLOR_F tone{};
    float corner = 0, scale = 0;
    int cell = 0, rows = 0, filled = 0, top = 0;
};

// Pictures of one ribbon's round, and which of them stands for `time`.
int WavePictures(int layer, double rate);
int WavePicture(int layer, double rate, double time);

}  // namespace otb
