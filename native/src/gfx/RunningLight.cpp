#include "gfx/RunningLight.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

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
        if (!end.picture.Make(host, int(end.box.right - end.box.left), int(end.box.bottom - end.box.top))) return false;
        end.picture.Window(end.box);
        end.left = std::numeric_limits<float>::max();  // not drawn yet
    }
    return true;
}

void RunningLight::Cover(End& end, float left) {
    const float round = (track.bottom - track.top) / 2, first = float(end.box.left), last = float(end.box.right);
    // With both round tips beyond this end the light covers all of it, or nothing.
    if (left + length <= first || left >= last) left = last;
    else if (left + round <= first && left + length - round >= last) left = first - round;
    if (left == end.left) return;
    end.left = left;
    const auto here = Shifted(track, end.box.left, end.box.top);
    const auto shape = Shifted({left, track.top, left + length, track.bottom}, end.box.left, end.box.top);
    end.picture.Draw([&](ID2D1DeviceContext* context) { Fill(context, shape, here, round, colour, scale); });
}

void RunningLight::Move(float x) {
    const float left = track.left + x;
    light.Move(left - float(straight), 0);
    for (End& end : ends) Cover(end, left);
}

void RunningLight::Show() {
    light.Show();
    for (End& end : ends) end.picture.Show();
}

}  // namespace otb
