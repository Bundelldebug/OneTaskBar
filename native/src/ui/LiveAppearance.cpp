#include "ui/LiveActivityView.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"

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
Com<ID2D1PathGeometry> clockShape;
void PrepareClock(ID2D1DeviceContext* context) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (identity.Get() == clockDevice.Get()) return;
    clockFilm.Reset();
    clockTile.Reset();
    clockShape.Reset();
    clockDevice = std::move(identity);
}
}  // namespace

UINT Accent(const activity::Item& item) {
    if (item.notice || (item.kind == activity::Kind::Countdown && item.label == L"power")) return item.accent;
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) return colour::kClockViolet;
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
    clockShape.Reset();
    clockDevice.Reset();
}

void ClockSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, float alpha) {
    PrepareClock(context);
    if (!clockFilm) {
        const D2D1_GRADIENT_STOP colours[] = {{0, D2D1::ColorF(colour::kClockTop, .93f)}, {.52f, D2D1::ColorF(colour::kClockMiddle, .96f)}, {1, D2D1::ColorF(colour::kClockBottom, .96f)}};
        Com<ID2D1GradientStopCollection> stops;
        stops = gradient::Stops(context, colours, 3);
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
    if (!clockTile) context->CreateSolidColorBrush(D2D1::ColorF(colour::kClockViolet), clockTile.Put());
    const float edge = std::min(box.right - box.left, box.bottom - box.top);
    if (!clockShape) clockShape = Squircle(D2D1::RectF(0, 0, 42, 42), 15, 2.6);
    if (clockTile && clockShape) {
        D2D1_MATRIX_3X2_F saved;
        context->GetTransform(&saved);
        context->SetTransform(D2D1::Matrix3x2F((box.right - box.left) / 42, 0, 0, (box.bottom - box.top) / 42, box.left, box.top) * saved);
        clockTile->SetOpacity(alpha);
        context->FillGeometry(clockShape.Get(), clockTile.Get());
        context->SetTransform(saved);
    }
    glyphs::Draw(context, activity::Glyph(item.kind), D2D1::ColorF(colour::kWhite, alpha), D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2), edge * .7f);
}
}  // namespace otb::live_view
