#include "dock/TopBar.h"
#include "gfx/Colours.h"
#include "gfx/Graphics.h"
#include "ui/ArtworkPalette.h"
#include <algorithm>

namespace otb {
namespace top_art {
Com<ID2D1Bitmap> Make(ID2D1DeviceContext* context, IWICBitmapSource* source) {
    Com<ID2D1Bitmap> bitmap;
    UINT width = 0, height = 0;
    if (!source || FAILED(source->GetSize(&width, &height)) || !width || !height)
        return bitmap;
    Com<IWICBitmapScaler> scaler;
    if (std::max(width, height) > 96 && SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapScaler(scaler.Put()))) {
        double scale = 96.0 / std::max(width, height);
        if (SUCCEEDED(scaler->Initialize(source, std::max(1u, UINT(width * scale)), std::max(1u, UINT(height * scale)), WICBitmapInterpolationModeFant)))
            source = scaler.Get();
    }
    context->CreateBitmapFromWicBitmap(source, bitmap.Put());
    return bitmap;
}
}

void TopBar::ClearArtwork() {
    coverArt = {};
    noticeArt.clear();
    artworkDevice.Reset();
    paletteKnown = false;
}

void TopBar::ReconcileNoticeIcons() {
    std::vector<Art> next(noticeIcons.size());
    for (size_t i = 0; i < next.size(); ++i) {
        next[i].source = noticeIcons[i];
        for (const auto& old : noticeArt)
            if (old.source.Get() == noticeIcons[i].Get()) {
                next[i].bitmap = old.bitmap;
                break;
            }
    }
    noticeArt = std::move(next);
}

void TopBar::PrepareArtwork(ID2D1DeviceContext* context) {
    Com<ID2D1Device> native;
    context->GetDevice(native.Put());
    auto identity = native.As<IUnknown>();
    if (identity.Get() != artworkDevice.Get()) {
        ClearArtwork();
        artworkDevice = std::move(identity);
    }
    IWICBitmapSource* cover = media.active ? media.cover.Get() : nullptr;
    if (cover != coverArt.source.Get()) {
        coverArt = {};
        coverArt.source = media.active ? media.cover : Com<IWICBitmapSource>();
        paletteKnown = false;
    }
    if (!paletteKnown) {
        chipTone = cover ? ArtworkPalette::Read(cover).background : D2D1::ColorF(colour::kBarPlaceholder);
        chipTone.a = 235 / 255.f;
        paletteKnown = true;
    }
    if (cover && !coverArt.bitmap) {
        coverArt.bitmap = top_art::Make(context, cover);
        if (coverArt.bitmap)
            ++artworkBuilds;
    }
    bool same = noticeArt.size() == noticeIcons.size();
    for (size_t i = 0; same && i < noticeIcons.size(); ++i)
        same = noticeArt[i].source.Get() == noticeIcons[i].Get();
    if (!same) {
        ReconcileNoticeIcons();
    }
    for (auto& icon : noticeArt)
        if (icon.source && !icon.bitmap) {
            icon.bitmap = top_art::Make(context, icon.source.Get());
            if (icon.bitmap)
                ++artworkBuilds;
        }
}
}
