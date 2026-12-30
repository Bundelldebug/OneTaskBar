// Artwork resources belong to the player and canonical D2D device, never a borrowed atlas context.
#include "ui/MediaCard.h"
#include "gfx/GradientStops.h"
#include "ui/ArtworkPalette.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"
#include <algorithm>
#include <cmath>

namespace otb {
void MediaCard::ClearArtwork() {
    oldBitmap.Reset();
    rippleAt = -1;
    coverBitmap.Reset();
    coverSource.Reset();
    coverDevice.Reset();
    coverTint.Reset();
    coverShape.Reset();
    coverCorner = -1;
}

void MediaCard::PrepareArtwork(ID2D1DeviceContext* context, const MediaSession::State& media) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    bool pictureChanged = !coverDevice || coverSource.Get() != media.cover.Get();
    bool deviceChanged = coverDevice.Get() != identity.Get();
    Com<ID2D1Bitmap> before = coverBitmap;
    const auto beforeTone = toneColor;
    if (pictureChanged || deviceChanged) {
        coverBitmap.Reset();
        coverTint.Reset();
        coverShape.Reset();
        coverCorner = -1;
        coverDevice = std::move(identity);
        if (pictureChanged) {
            coverSource = media.cover;
            ArtworkPalette palette = ArtworkPalette::Read(media.cover.Get());
            progressColor = palette.progress;
            toneColor = palette.background;
        }
    }
    if (media.cover && !coverBitmap) {
        if (SUCCEEDED(context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(coverBitmap.Put())))) ++artworkBuilds;
    }
    if (pictureChanged || deviceChanged) {
        const float change = std::fabs(toneColor.r - beforeTone.r) + std::fabs(toneColor.g - beforeTone.g) + std::fabs(toneColor.b - beforeTone.b);
        if (rippleOn && !deviceChanged && before && coverBitmap && change > .08f && style::Animations()) {
            oldBitmap = std::move(before);
            oldTone = beforeTone;
            rippleAt = FrameClock::Paced();
        } else {
            oldBitmap.Reset();
            rippleAt = -1;
        }
    }
}

void MediaCard::DrawSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner, const MediaSession::State& media, float opacity) {
    PrepareArtwork(context, media);
    if (!coverBitmap) return;
    if (!coverShape || coverCorner != corner || coverBounds.left != rect.left || coverBounds.top != rect.top ||
        coverBounds.right != rect.right || coverBounds.bottom != rect.bottom) {
        coverShape.Reset();
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, corner, corner), coverShape.Put());
        coverBounds = rect;
        coverCorner = corner;
    }
    if (!coverTint) {
        D2D1_COLOR_F tone = D2D1::ColorF(std::round(toneColor.r * 255 * .2f) / 255, std::round(toneColor.g * 255 * .2f) / 255, std::round(toneColor.b * 255 * .2f) / 255);
        D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(tone.r, tone.g, tone.b, 176 / 255.f)}, {1.f, D2D1::ColorF(tone.r, tone.g, tone.b, 196 / 255.f)}};
        Com<ID2D1GradientStopCollection> collection;
        collection = gradient::Stops(context, stops, 2);
        if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, rect.top), D2D1::Point2F(0, rect.bottom)), collection.Get(), coverTint.Put());
    }
    if (oldBitmap && Rippling()) {
        DrawRippleSurface(context, rect, corner, opacity);
        return;
    }
    oldBitmap.Reset();
    context->PushLayer(D2D1::LayerParameters1(rect, coverShape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
    auto size = coverBitmap->GetSize();
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    float scale = std::max(w / size.width, h / size.height), sw = w / scale, sh = h / scale;
    auto source = D2D1::RectF((size.width - sw) / 2, (size.height - sh) / 2, (size.width + sw) / 2, (size.height + sh) / 2);
    context->DrawBitmap(coverBitmap.Get(), rect, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &source);
    if (coverTint) {
        coverTint->SetStartPoint(D2D1::Point2F(0, rect.top));
        coverTint->SetEndPoint(D2D1::Point2F(0, rect.bottom));
        context->FillRectangle(rect, coverTint.Get());
    }
    context->PopLayer();
}
}  // namespace otb
