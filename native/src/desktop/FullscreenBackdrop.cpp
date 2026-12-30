#include "desktop/FullscreenMedia.h"
#include "gfx/Colours.h"
#include "ui/Style.h"

namespace otb {
void FullscreenMedia::PrepareBackdrop(ID2D1DeviceContext* context) {
    if (backdrop || !wallpaper.picture) return;
    context->CreateBitmapFromWicBitmap(wallpaper.picture.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(backdrop.Put()));
    if (!backdrop || !style::Glass95() || !blurWallpaper) return;
    // Rasterize the diffuse reference wallpaper once at its existing half-detail size, not on every wave frame.
    Com<ID2D1BitmapRenderTarget> target;
    if (FAILED(context->CreateCompatibleRenderTarget(backdrop->GetSize(), target.Put()))) return;
    auto draw = target.As<ID2D1DeviceContext>();
    if (!draw) return;
    constexpr CLSID gaussian = {0x1FEB6D69, 0x2FE6, 0x4AC9, {0x8C, 0x58, 0x1D, 0x7F, 0x93, 0xE7, 0xA6, 0xA5}};
    Com<ID2D1Effect> effect;
    if (FAILED(draw->CreateEffect(gaussian, effect.Put()))) return;
    float deviation = 10;
    UINT32 hard = 1;
    effect->SetValue(0, D2D1_PROPERTY_TYPE_FLOAT, reinterpret_cast<const BYTE*>(&deviation), sizeof(deviation));
    effect->SetValue(2, D2D1_PROPERTY_TYPE_ENUM, reinterpret_cast<const BYTE*>(&hard), sizeof(hard));
    effect->SetInput(0, backdrop.Get());
    target->SetDpi(96, 96);
    target->BeginDraw();
    target->Clear(D2D1::ColorF(colour::kBlack, 0));
    draw->DrawImage(effect.Get());
    if (SUCCEEDED(target->EndDraw())) target->GetBitmap(frostedBackdrop.Put());
}
}  // namespace otb
