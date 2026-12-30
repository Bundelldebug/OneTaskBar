#include "ui/BlurIn.h"
#include "gfx/Colours.h"

#include <d2d1effects.h>

#include <algorithm>
#include <cmath>

#include "gfx/Graphics.h"

namespace otb::blur_in {

namespace {

Com<ID2D1DeviceContext> side;
Com<ID2D1Bitmap1> canvas;
Com<ID2D1Effect> blur;
ID2D1Device* owner = nullptr;
UINT canvasWidth = 0, canvasHeight = 0;

}  // namespace

void Release() {
    blur.Reset();
    canvas.Reset();
    side.Reset();
    owner = nullptr;
    canvasWidth = canvasHeight = 0;
}

static bool DrawBlurLayer(ID2D1DeviceContext*& context, auto& draw, const UINT& width, const UINT& height) {
    if (width > 4096 || height > 4096) {
        draw(context);
        return true;
    }
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    if (!device) {
        draw(context);
        return true;
    }
    if (device.Get() != owner) {
        Release();
        if (FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, side.Put())) || !side) {
            draw(context);
            return true;
        }
        side->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        owner = device.Get();
    }
    if (!canvas || width > canvasWidth || height > canvasHeight) {
        canvas.Reset();
        canvasWidth = std::max(width, canvasWidth);
        canvasHeight = std::max(height, canvasHeight);
        D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(side->CreateBitmap(D2D1::SizeU(canvasWidth, canvasHeight), nullptr, 0, properties, canvas.Put())) || !canvas) {
            canvasWidth = canvasHeight = 0;
            draw(context);
            return true;
        }
    }
    if (!blur && FAILED(context->CreateEffect(CLSID_D2D1GaussianBlur, blur.Put()))) {
        draw(context);
        return true;
    }
    side->SetTarget(canvas.Get());
    side->BeginDraw();
    return false;
}

void Draw(ID2D1DeviceContext* context, const D2D1_RECT_F& area, float sigma, const std::function<void(ID2D1DeviceContext*)>& draw) {
    if (sigma < .25f) {
        draw(context);
        return;
    }
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    const float scale = std::max(.01f, std::sqrt(transform._11 * transform._11 + transform._12 * transform._12));
    const float pad = std::ceil(sigma * scale * 3);
    // The area in pixels, with room for the blur to spread.
    auto map = [&](float x, float y) { return D2D1::Point2F(x * transform._11 + y * transform._21 + transform._31, x * transform._12 + y * transform._22 + transform._32); };
    D2D1_POINT_2F a = map(area.left, area.top);
    D2D1_POINT_2F b = map(area.right, area.bottom);
    const float left = std::floor(std::min(a.x, b.x) - pad), top = std::floor(std::min(a.y, b.y) - pad);
    const UINT width = UINT(std::max(1.f, std::ceil(std::max(a.x, b.x) + pad - left)));
    const UINT height = UINT(std::max(1.f, std::ceil(std::max(a.y, b.y) + pad - top)));
    if (DrawBlurLayer(context, draw, width, height)) return;
    side->Clear(D2D1::ColorF(colour::kBlack, 0));
    D2D1_MATRIX_3X2_F moved = transform;
    moved._31 -= left;
    moved._32 -= top;
    side->SetTransform(moved);
    draw(side.Get());
    side->EndDraw();
    side->SetTarget(nullptr);
    blur->SetInput(0, canvas.Get());
    blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, sigma * scale);
    blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    const D2D1_RECT_F used = D2D1::RectF(-pad, -pad, float(width) + pad, float(height) + pad);
    context->DrawImage(blur.Get(), D2D1::Point2F(left, top), used);
    context->SetTransform(transform);
}

}  // namespace otb::blur_in
