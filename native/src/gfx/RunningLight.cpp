#include "gfx/RunningLight.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gfx/Surface.h"

namespace otb {
// The track cuts twice, by its outline and by its bounds, as a Sprite's Window does.
void running_light::Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& shape, const D2D1_RECT_F& track, float round, const D2D1_COLOR_F& colour, float scale) {
    Com<ID2D1SolidColorBrush> brush;
    Com<ID2D1RoundedRectangleGeometry> outline;
    Com<ID2D1RectangleGeometry> bounds;
    auto* factory = Graphics::Instance().D2DFactory();
    context->CreateSolidColorBrush(colour, brush.Put());
    factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(track, round, round), outline.Put());
    factory->CreateRectangleGeometry(track, bounds.Put());
    if (!brush || !outline || !bounds) return;
    D2D1_MATRIX_3X2_F base{};
    context->GetTransform(&base);
    context->SetTransform(D2D1::Matrix3x2F::Scale(1 / scale, 1 / scale) * base);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), bounds.Get()), nullptr);
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), outline.Get()), nullptr);
    context->FillRoundedRectangle(D2D1::RoundedRect(shape, round, round), brush.Get());
    context->PopLayer();
    context->PopLayer();
    context->SetTransform(base);
}

namespace {
using running_light::Fill;
constexpr int kSteps = 16;  // pictures of a tip for each pixel it goes: none is further than 1/32 of a pixel off

D2D1_RECT_F Shifted(const D2D1_RECT_F& box, LONG x, LONG y) { return {box.left - float(x), box.top - float(y), box.right - float(x), box.bottom - float(y)}; }
}  // namespace

bool RunningLight::Make(Surface& host, const D2D1_RECT_F& along, float long_, const D2D1_COLOR_F& tone) {
    if (light.Made() && scale == host.Scale() && length == long_ && !std::memcmp(&track, &along, sizeof(track)) && !std::memcmp(&colour, &tone, sizeof(colour))) return true;
    track = along;
    colour = tone;
    length = long_;
    scale = host.Scale();
    const float round = (track.bottom - track.top) / 2;
    const RECT whole{LONG(std::floor(track.left)), LONG(std::floor(track.top)), LONG(std::ceil(track.right)), LONG(std::ceil(track.bottom))};
    straight = LONG(std::ceil(track.left + round));
    const LONG last = LONG(std::floor(track.right - round));
    if (last <= straight || !light.Make(host, int(std::ceil(length)), int(whole.bottom - whole.top))) return false;
    // Along the straight part only the track's top and bottom cut.
    const auto far_ = D2D1::RectF(-length, track.top - float(whole.top), length * 3, track.bottom - float(whole.top));
    light.Draw([&](ID2D1DeviceContext* context) { Fill(context, D2D1::RectF(0, far_.top, length, far_.bottom), far_, round, colour, scale); });
    light.Window({straight, whole.top, last, whole.bottom});
    ends[0].box = {whole.left, whole.top, straight, whole.bottom};
    ends[1].box = {last, whole.top, whole.right, whole.bottom};
    for (End& end : ends) {
        // Both tips are never at the same end at once, or the pictures below would not be all there are.
        const float first = float(end.box.left), over = float(end.box.right) + round - first;
        if (length < over + round) return false;
        end.steps = int(std::ceil(over * kSteps));
        const int width = int(end.box.right - end.box.left), high = int(end.box.bottom - end.box.top), pictures = 2 + 2 * (end.steps + 1);
        if (!end.picture.Make(host, width, high * pictures)) return false;
        const auto here = Shifted(track, end.box.left, end.box.top);
        end.picture.Draw([&](ID2D1DeviceContext* context) {
            for (int picture = 1; picture < pictures; ++picture) {  // the first is of no light
                const float down = float(picture * high), at = LeftOf(end, picture) - first;
                Fill(context, {at, here.top + down, at + length, here.bottom + down}, {here.left, here.top + down, here.right, here.bottom + down}, round, colour, scale);
            }
        });
        end.picture.Window(end.box);
    }
    return true;
}

// Which light a picture of an end is of: all of the end lit, the front tip on its way in, the rear tip on its way out.
float RunningLight::LeftOf(const End& end, int picture) const {
    const float round = (track.bottom - track.top) / 2, first = float(end.box.left);
    if (picture == 1) return first - (length - float(end.box.right) + first) / 2;
    const int step = picture - 2;
    return step <= end.steps ? first - length + float(step) / kSteps : first - round + float(step - end.steps - 1) / kSteps;
}

int RunningLight::PictureFor(const End& end, float left) const {
    const float round = (track.bottom - track.top) / 2, first = float(end.box.left), last = float(end.box.right);
    if (left + length <= first || left >= last) return 0;
    if (left + round <= first && left + length - round >= last) return 1;
    const bool front = left + round <= first;
    const int step = std::clamp(int(std::lround((left - (front ? first - length : first - round)) * kSteps)), 0, end.steps);
    return 2 + (front ? 0 : end.steps + 1) + step;
}

void RunningLight::Move(float x) {
    const float left = track.left + x;
    light.Move(left - float(straight), 0);
    for (End& end : ends) end.picture.Move(0, -float(PictureFor(end, left)) * float(end.box.bottom - end.box.top));
}

void RunningLight::Show() {
    light.Show();
    for (End& end : ends) end.picture.Show();
}

}  // namespace otb
