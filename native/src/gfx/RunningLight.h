#pragma once
#include "gfx/MovingPicture.h"

namespace otb {
namespace running_light {
// Fills the part of `shape` that is on the track; both in pixels.
void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, const D2D1_RECT_F& track, float round, const D2D1_COLOR_F& colour, float scale);
}  // namespace running_light

// A short light with round ends that runs along a thin track with round ends (in the window's device pixels), cut by the
// track where it enters and leaves. Where the track is straight the light's own picture is moved. The few pixels of each
// round end are a picture of their own, drawn again only in the frames in which a tip of the light crosses them: the
// desktop compositor cuts round corners unlike Direct2D.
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
        float left = 0;  // the light's left end it was drawn for
    };
    void Cover(End& end, float left);

    MovingPicture light;
    End ends[2];
    D2D1_RECT_F track{};
    D2D1_COLOR_F colour{};
    float length = 0, scale = 0;
    LONG straight = 0;  // where the first round end stops
};

}  // namespace otb
