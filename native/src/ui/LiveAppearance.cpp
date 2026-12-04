#include "ui/LiveActivityView.h"

#include <algorithm>
#include <map>
#include "shell/Icons.h"
#include "ui/ArtworkPalette.h"
#include "ui/Glyphs.h"
#include "ui/Shapes.h"

namespace otb::live_view {
namespace {
std::map<std::wstring, UINT> iconColours;
Com<IUnknown> clockDevice;
Com<ID2D1LinearGradientBrush> clockFilm;
Com<ID2D1SolidColorBrush> clockTile;
void PrepareClock(ID2D1DeviceContext* context) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (identity.Get() == clockDevice.Get()) return;
    clockFilm.Reset();
    clockTile.Reset();
    clockDevice = std::move(identity);
}
}  // namespace

UINT Accent(const activity::Item& item) {
    if (item.notice) return item.accent;
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) return 0x625DE0;
    if (!item.icon.empty()) {
        const auto found = iconColours.find(item.icon);
        if (found != iconColours.end()) return found->second;
        if (auto image = Icons::Original(item.icon, 32)) {
            const auto colour = ArtworkPalette::Read(image.Get()).dominant;
            auto byte = [](float value) { return UINT(std::clamp(int(value * 255 + .5f), 0, 255)); };
            const UINT rgb = byte(colour.r) << 16 | byte(colour.g) << 8 | byte(colour.b);
            if (iconColours.size() >= 64) iconColours.clear();
            iconColours[item.icon] = rgb;
            return rgb;
        }
    }
    return activity::Colour(item.kind);
}

void ClearAppearance() {
    iconColours.clear();
    clockFilm.Reset();
    clockTile.Reset();
    clockDevice.Reset();
}

void ClockSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float alpha) {
    PrepareClock(context);
    if (!clockFilm) {
        const D2D1_GRADIENT_STOP colours[] = {{0, D2D1::ColorF(0x4A365F, .93f)}, {.52f, D2D1::ColorF(0x1D2939, .96f)}, {1, D2D1::ColorF(0x210708, .96f)}};
        Com<ID2D1GradientStopCollection> stops;
        context->CreateGradientStopCollection(colours, 3, stops.Put());
        if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom)), stops.Get(), clockFilm.Put());
    }
    if (clockFilm) {
        clockFilm->SetStartPoint(D2D1::Point2F(box.left, box.top));
        clockFilm->SetEndPoint(D2D1::Point2F(box.right, box.bottom));
        clockFilm->SetOpacity(alpha);
        context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), clockFilm.Get());
    }
}

void ClockIcon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha) {
    PrepareClock(context);
    if (!clockTile) context->CreateSolidColorBrush(D2D1::ColorF(0x625DE0), clockTile.Put());
    const float edge = std::min(box.right - box.left, box.bottom - box.top);
    const auto shape = Squircle(box, edge * 15 / 42, 2.6);
    if (clockTile && shape) {
        clockTile->SetOpacity(alpha);
        context->FillGeometry(shape.Get(), clockTile.Get());
    }
    glyphs::Draw(context, activity::Glyph(item.kind), D2D1::ColorF(1, 1, 1, alpha), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2), edge * .7f);
}
}  // namespace otb::live_view
