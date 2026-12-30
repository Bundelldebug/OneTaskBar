#include "gfx/MovingPicture.h"

#include "gfx/Colours.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "gfx/WinComp.h"

namespace otb {
namespace {
// Clear pixels around the picture: at its very edge the compositor would soften what is drawn there once more.
constexpr int kMargin = 1;
constexpr UINT kWindowSide = WM_APP + 1, kPictureSide = WM_APP + 2;
}  // namespace

std::vector<MovingPicture::Handing> MovingPicture::waiting;

// Several pictures moved in one frame are handed over together, at its end.
void MovingPicture::Commit() {
    static const char key = 0;
    FrameClock::Instance().Later(&key, [] {
        if (auto* device = Graphics::Instance().Composition()) device->Commit();
    });
}

// A window that draws the part itself again, or no longer, reaches the compositor by the other way, and only when the
// message loop has gone round. So the window's side goes first and the picture directly after it: at most one frame
// shows both or neither.
LRESULT CALLBACK MovingPicture::HandOver(HWND window, UINT message, WPARAM w, LPARAM l) {
    static std::vector<Handing> going;
    if (message == kWindowSide) {
        going.insert(going.end(), waiting.begin(), waiting.end());
        waiting.clear();
        wc::Compositor::Instance().CommitNow();
        PostMessageW(window, kPictureSide, 0, 0);
        return 0;
    }
    if (message == kPictureSide) {
        for (const auto& turn : going) {
            if (turn.on) turn.parent->AddVisual(turn.frame.Get(), FALSE, nullptr);
            else turn.parent->RemoveVisual(turn.frame.Get());
        }
        going.clear();
        if (auto* device = Graphics::Instance().Composition()) device->Commit();
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void MovingPicture::Queue(bool on) {
    static const HWND window = [] {
        WNDCLASSW kind{};
        kind.lpfnWndProc = &MovingPicture::HandOver;
        kind.hInstance = GetModuleHandleW(nullptr);
        kind.lpszClassName = L"OneTaskBar.Native.HandOver";
        RegisterClassW(&kind);
        return CreateWindowExW(0, kind.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, kind.hInstance, nullptr);
    }();
    if (waiting.empty()) PostMessageW(window, kWindowSide, 0, 0);
    waiting.push_back({parent, frame, on});
    shown = on;
}

void MovingPicture::Show() {
    if (frame && !shown) Queue(true);
}

void MovingPicture::Hide() {
    if (frame && shown) Queue(false);
}

void MovingPicture::Close() {
    Hide();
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

}  // namespace otb
