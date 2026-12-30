#include "gfx/MovingPicture.h"

#include "gfx/Colours.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"

namespace otb {
namespace {
// Clear pixels around the picture: at its very edge the compositor would soften what is drawn there once more.
constexpr int kMargin = 1;
}  // namespace

// Several pictures moved in one frame are handed over together, at its end.
void MovingPicture::Commit() {
    static const char key = 0;
    FrameClock::Instance().Later(&key, [] {
        if (auto* device = Graphics::Instance().Composition()) device->Commit();
    });
}

void MovingPicture::Close() {
    if (parent && frame && shown) {
        // The window's own picture, which draws the moving part itself from now on, may arrive a frame later than this
        // would: the picture stays for one more frame, so that the part is never missing.
        FrameClock::Instance().Run(frame.Get(), [parent = parent, frame = frame](double) {
            parent->RemoveVisual(frame.Get());
            Commit();
            return false;
        });
    } else if (parent && frame) {
        parent->RemoveVisual(frame.Get());
    }
    visual.Reset();
    surface.Reset();
    frame.Reset();
    parent.Reset();
    width = height = 0;
    shown = false;
}

bool MovingPicture::Make(Surface& host, int wide, int high) {
    if (frame && wide == width && high == height && scale == host.Scale()) return true;
    Close();
    auto* device = Graphics::Instance().Composition();
    if (wide <= 0 || high <= 0 || !device) return false;
    auto over = host.Over();
    if (!over || FAILED(device->CreateVisual(frame.Put())) || FAILED(device->CreateVisual(visual.Put())) ||
        FAILED(device->CreateSurface(UINT(wide + 2 * kMargin), UINT(high + 2 * kMargin), DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, surface.Put())) ||
        FAILED(visual->SetContent(surface.Get())) || FAILED(frame->AddVisual(visual.Get(), FALSE, nullptr))) {
        Close();
        return false;
    }
    parent = std::move(over);
    width = wide;
    height = high;
    scale = host.Scale();
    turned = 0;
    atX = atY = 0;
    visual->SetOffsetX(float(-kMargin));
    visual->SetOffsetY(float(-kMargin));
    return true;
}

void MovingPicture::Draw(const std::function<void(ID2D1DeviceContext*)>& draw) {
    if (!surface) return;
    Com<ID2D1DeviceContext> context;
    POINT offset{};
    HRESULT hr = surface->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext), context.PutVoid(), &offset);
    if (FAILED(hr)) return Surface::Failed("BeginDraw of a moving picture", hr);
    context->SetDpi(96, 96);
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const auto whole = D2D1::Matrix3x2F::Translation(float(offset.x), float(offset.y));
    const auto corner = D2D1::Matrix3x2F::Translation(float(offset.x + kMargin), float(offset.y + kMargin));
    context->SetTransform(whole);
    context->PushAxisAlignedClip(D2D1::RectF(0, 0, float(width + 2 * kMargin), float(height + 2 * kMargin)), D2D1_ANTIALIAS_MODE_ALIASED);
    context->Clear(D2D1::ColorF(colour::kBlack, 0));
    context->PopAxisAlignedClip();
    context->SetTransform(corner);
    context->PushAxisAlignedClip(D2D1::RectF(0, 0, float(width), float(height)), D2D1_ANTIALIAS_MODE_ALIASED);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * corner);
    draw(context.Get());
    context->PopAxisAlignedClip();
    hr = surface->EndDraw();
    if (FAILED(hr)) Surface::Failed("EndDraw of a moving picture", hr);
    Commit();
}

void MovingPicture::Window(const RECT& box) {
    Window(box, D2D1::RectF(float(box.left), float(box.top), float(box.right), float(box.bottom)), 0);
}

void MovingPicture::Window(const RECT& box, const D2D1_RECT_F& within, float radius) {
    auto* device = Graphics::Instance().Composition();
    Com<IDCompositionRectangleClip> clip;
    if (!frame || !device || FAILED(device->CreateRectangleClip(clip.Put()))) return;
    clip->SetLeft(within.left - float(box.left));
    clip->SetTop(within.top - float(box.top));
    clip->SetRight(within.right - float(box.left));
    clip->SetBottom(within.bottom - float(box.top));
    clip->SetTopLeftRadiusX(radius);
    clip->SetTopLeftRadiusY(radius);
    clip->SetTopRightRadiusX(radius);
    clip->SetTopRightRadiusY(radius);
    clip->SetBottomLeftRadiusX(radius);
    clip->SetBottomLeftRadiusY(radius);
    clip->SetBottomRightRadiusX(radius);
    clip->SetBottomRightRadiusY(radius);
    frame->SetClip(clip.Get());
    frame->SetOffsetX(float(box.left));
    frame->SetOffsetY(float(box.top));
    Commit();
}

void MovingPicture::Move(float x, float y) {
    if (!visual || (x == atX && y == atY)) return;
    if (x != atX) visual->SetOffsetX(x - kMargin);
    if (y != atY) visual->SetOffsetY(y - kMargin);
    atX = x;
    atY = y;
    Commit();
}

void MovingPicture::Turn(float degrees, float x, float y) {
    if (!visual || degrees == turned) return;
    turned = degrees;
    visual->SetTransform(D2D1::Matrix3x2F::Rotation(degrees, D2D1::Point2F(x + kMargin, y + kMargin)));
    Commit();
}

void MovingPicture::Show() {
    if (!frame || shown) return;
    shown = SUCCEEDED(parent->AddVisual(frame.Get(), FALSE, nullptr));
    Commit();
}

}  // namespace otb
