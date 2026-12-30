#include "gfx/Sprite.h"
#include "gfx/Colours.h"

#include "core/Log.h"
#include "gfx/Surface.h"

namespace otb {
namespace {
template <class T>
Com<wc::C::IVisual> AsVisual(const Com<T>& visual) { return visual.template As<wc::C::IVisual>(); }

Com<wc::C::IVisualCollection> Children(wc::C::IContainerVisual* parent) {
    Com<wc::C::IVisualCollection> children;
    if (parent) parent->get_Children(children.Put());
    return children;
}
}  // namespace

Sprite::~Sprite() { Close(); }

void Sprite::Close() {
    if (parent && frame)
        if (auto children = Children(parent.Get())) children->Remove(AsVisual(frame).Get());
    for (int i = 0; i < kMost; ++i) {
        if (visuals[i]) visuals[i]->put_Brush(nullptr);
        if (surfaces[i])
            if (auto closable = surfaces[i].As<ABI::Windows::Foundation::IClosable>()) closable->Close();
        visuals[i].Reset();
        surfaces[i].Reset();
    }
    frame.Reset();
    parent.Reset();
    width = height = count = 0;
    shown = false;
}

bool Sprite::Make(Surface& host, int wide, int high, int pictures, bool within) {
    if (parent && wide == width && high == height && pictures == count && scale == host.Scale()) return true;
    Close();
    if (wide <= 0 || high <= 0 || pictures < 1 || pictures > kMost) return false;
    auto& comp = wc::Compositor::Instance();
    if (!comp.Get() || !comp.Device() || FAILED(comp.Get()->CreateContainerVisual(frame.Put()))) return false;
    for (int i = 0; i < pictures; ++i) {
        const ABI::Windows::Foundation::Size size{float(wide), float(high)};
        Com<wc::C::ICompositionSurfaceBrush> brush;
        if (FAILED(comp.Device()->CreateDrawingSurface(size, ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                                                       ABI::Windows::Graphics::DirectX::DirectXAlphaMode_Premultiplied, surfaces[i].Put())) ||
            FAILED(comp.Get()->CreateSurfaceBrushWithSurface(surfaces[i].As<wc::C::ICompositionSurface>().Get(), brush.Put())) ||
            FAILED(comp.Get()->CreateSpriteVisual(visuals[i].Put()))) {
            Close();
            return false;
        }
        visuals[i]->put_Brush(brush.As<wc::C::ICompositionBrush>().Get());
        AsVisual(visuals[i])->put_Size({float(wide), float(high)});
        if (auto children = Children(frame.Get())) children->InsertAtTop(AsVisual(visuals[i]).Get());
    }
    AsVisual(frame)->put_IsVisible(false);
    parent = within ? host.Content() : host.Root();
    if (auto children = Children(parent.Get())) children->InsertAtTop(AsVisual(frame).Get());
    width = wide;
    height = high;
    count = pictures;
    scale = host.Scale();
    // The first drawing of a composition surface has to be all of it.
    for (int i = 0; i < count; ++i) Draw(i, {0, 0, wide, high}, [](ID2D1DeviceContext*) {});
    return true;
}

void Sprite::Draw(int picture, const RECT& part, const std::function<void(ID2D1DeviceContext*)>& draw) {
    if (picture < 0 || picture >= count || !surfaces[picture]) return;
    const RECT inside{std::max(0L, part.left), std::max(0L, part.top), std::min(LONG(width), part.right), std::min(LONG(height), part.bottom)};
    if (inside.right <= inside.left || inside.bottom <= inside.top) return;
    Com<wc::ICompositionDrawingSurfaceInterop> drawing;
    if (FAILED(surfaces[picture]->QueryInterface(wc::IID_DrawingSurfaceInterop, drawing.PutVoid()))) return;
    Com<ID2D1DeviceContext> context;
    POINT offset{};
    HRESULT hr = drawing->BeginDraw(&inside, __uuidof(ID2D1DeviceContext), context.PutVoid(), &offset);
    if (FAILED(hr)) return Surface::Failed("BeginDraw of a sprite", hr);
    offset.x -= inside.left;
    offset.y -= inside.top;
    context->SetDpi(96, 96);
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    context->SetTransform(D2D1::Matrix3x2F::Translation(float(offset.x), float(offset.y)));
    context->PushAxisAlignedClip(D2D1::RectF(float(inside.left), float(inside.top), float(inside.right), float(inside.bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
    context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(float(offset.x), float(offset.y)));
    context->Clear(D2D1::ColorF(colour::kBlack, 0));
    draw(context.Get());
    context->PopAxisAlignedClip();
    hr = drawing->EndDraw();
    if (FAILED(hr)) Surface::Failed("EndDraw of a sprite", hr);
}

void Sprite::Window(const RECT& box, ID2D1Geometry* within) {
    if (!frame) return;
    auto* factory = Graphics::Instance().D2DFactory();
    const auto cut = D2D1::RectF(0, 0, float(box.right - box.left), float(box.bottom - box.top));
    Com<ID2D1RectangleGeometry> whole;
    factory->CreateRectangleGeometry(cut, whole.Put());
    Com<ID2D1Geometry> shape = whole.As<ID2D1Geometry>();
    if (within) {
        Com<ID2D1PathGeometry> both;
        Com<ID2D1GeometrySink> sink;
        const auto shift = D2D1::Matrix3x2F::Translation(-float(box.left), -float(box.top));
        if (SUCCEEDED(factory->CreatePathGeometry(both.Put())) && SUCCEEDED(both->Open(sink.Put()))) {
            whole->CombineWithGeometry(within, D2D1_COMBINE_MODE_INTERSECT, &shift, .1f, sink.Get());
            if (SUCCEEDED(sink->Close())) shape = both.As<ID2D1Geometry>();
        }
    }
    auto clip = wc::Compositor::Instance().GeometryClip(shape.Get());
    auto visual = AsVisual(frame);
    visual->put_Size({cut.right, cut.bottom});
    visual->put_Offset({float(box.left), float(box.top), 0});
    if (clip) visual->put_Clip(clip.Get());
}

void Sprite::Move(int picture, float x, float y) {
    if (picture >= 0 && picture < count && visuals[picture]) AsVisual(visuals[picture])->put_Offset({x, y, 0});
}

void Sprite::Turn(int picture, float degrees, float x, float y) {
    if (picture < 0 || picture >= count || !visuals[picture]) return;
    auto visual = AsVisual(visuals[picture]);
    visual->put_CenterPoint({x, y, 0});
    visual->put_RotationAngleInDegrees(degrees);
}

void Sprite::Show(bool visible) {
    if (!frame || visible == shown) return;
    shown = visible;
    AsVisual(frame)->put_IsVisible(visible);
}

}  // namespace otb
