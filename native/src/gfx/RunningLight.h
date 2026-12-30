#pragma once
#include "gfx/MovingPicture.h"

namespace otb {
namespace running_light {
// Fills the part of `shape` that is on the track; both in pixels.
void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, const D2D1_RECT_F& track, float round, const D2D1_COLOR_F& colour, float scale);
}  // namespace running_light

// A short light with round ends that runs along a thin track with round ends (in the window's device pixels), cut by the
// track where it enters and leaves. Where the track is straight the light's own picture is moved. The few pixels of each
// round end are a strip of pictures, one for each place of a tip, drawn once: the desktop compositor cuts round corners
// unlike Direct2D, and the light turns so slowly at the ends that drawing them anew took more than half of the frames.
class RunningLight {
public:
    bool Make(Surface& host, const D2D1_RECT_F& track, float length, const D2D1_COLOR_F& colour);
    bool Made() const { return light.Made(); }
    // The light's left end, from the left end of the track.
    void Move(float x);
    void Show();

private:
    struct End {
        MovingPicture picture;
        RECT box{};
        int steps = 0;  // of one tip on its way across
    };
    float LeftOf(const End& end, int picture) const;
    int PictureFor(const End& end, float left) const;

    MovingPicture light;
    End ends[2];
    D2D1_RECT_F track{};
    D2D1_COLOR_F colour{};
    float length = 0, scale = 0;
    LONG straight = 0;  // where the first round end stops
};

}  // namespace otb
