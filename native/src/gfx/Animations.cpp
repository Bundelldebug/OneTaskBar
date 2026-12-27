#include "gfx/Animations.h"

#include <winstring.h>

#include "core/Log.h"

namespace otb::wc {
namespace {
constexpr GUID kKeyFrame{0x126E7F22, 0x3AE9, 0x4540, {0x9A, 0x8A, 0xDE, 0xAE, 0x8A, 0x4A, 0x4A, 0x84}};
constexpr GUID kVector3{0xC8039DAA, 0xA281, 0x43C2, {0xA7, 0x3D, 0xB6, 0x8E, 0x3C, 0x53, 0x3C, 0x40}};
constexpr GUID kCompositor2{0x735081DC, 0x5E24, 0x45DA, {0xA3, 0x8F, 0xE3, 0x2C, 0xC3, 0x49, 0xA9, 0xA0}};

struct Offset {
    HSTRING_HEADER header{};
    HSTRING name = nullptr;
    Offset() { WindowsCreateStringReference(L"Offset", 6, &header, &name); }
};

Com<C::ICompositionEasingFunction> Easing(int steps) {
    Com<C::ICompositionEasingFunction> easing;
    auto* compositor = Compositor::Instance().Get();
    if (steps > 0) {
        Com<ICompositor2> second;
        Com<IUnknown> made;
        if (SUCCEEDED(compositor->QueryInterface(kCompositor2, second.PutVoid())) && SUCCEEDED(second->CreateStepEasingFunctionWithStepCount(steps, made.Put())))
            easing = made.As<C::ICompositionEasingFunction>();
    } else {
        Com<C::ILinearEasingFunction> linear;
        if (SUCCEEDED(compositor->CreateLinearEasingFunction(linear.Put()))) easing = linear.As<C::ICompositionEasingFunction>();
    }
    return easing;
}
}  // namespace

bool Slide(C::IVisual* visual, N::Vector3 from, N::Vector3 to, double seconds, int steps) {
    if (!visual || seconds <= 0) return false;
    Com<C::IVector3KeyFrameAnimation> made;
    HRESULT hr = Compositor::Instance().Get()->CreateVector3KeyFrameAnimation(made.Put());
    auto easing = Easing(steps);
    if (FAILED(hr) || !easing) return false;
    Com<IVector3KeyFrameAnimation> frames;
    Com<IKeyFrameAnimation> timing;
    auto* raw = reinterpret_cast<IUnknown*>(made.Get());
    if (FAILED(raw->QueryInterface(kVector3, frames.PutVoid())) || FAILED(raw->QueryInterface(kKeyFrame, timing.PutVoid()))) return false;
    frames->InsertKeyFrameWithEasingFunction(0, from, easing.Get());
    frames->InsertKeyFrameWithEasingFunction(1, to, easing.Get());
    timing->put_Duration(INT64(seconds * 1e7));
    timing->put_IterationBehavior(1);
    Com<C::ICompositionObject> object;
    Com<C::ICompositionAnimation> animation;
    if (FAILED(visual->QueryInterface(__uuidof(C::ICompositionObject), object.PutVoid())) ||
        FAILED(raw->QueryInterface(__uuidof(C::ICompositionAnimation), animation.PutVoid()))) return false;
    Offset offset;
    hr = object->StartAnimation(offset.name, animation.Get());
    if (FAILED(hr)) Log("surface", "the compositor's own motion failed " + std::to_string(long(hr)));
    return SUCCEEDED(hr);
}

void StopSlide(C::IVisual* visual) {
    Com<C::ICompositionObject> object;
    if (!visual || FAILED(visual->QueryInterface(__uuidof(C::ICompositionObject), object.PutVoid()))) return;
    Offset offset;
    object->StopAnimation(offset.name);
}

}  // namespace otb::wc
