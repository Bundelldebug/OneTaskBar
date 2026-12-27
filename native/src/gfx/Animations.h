#pragma once
#include "gfx/WinComp.h"

// Animations the desktop compositor runs by itself: once started they cost this process nothing.
// IIDs and slot orders read from Windows.UI.winmd with Windows PowerShell reflection on 2026-12-27.
namespace otb::wc {

struct IKeyFrameAnimation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DelayTime(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_DelayTime(INT64 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Duration(INT64* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Duration(INT64 value) = 0;  // 100 ns
    virtual HRESULT STDMETHODCALLTYPE get_IterationBehavior(int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IterationBehavior(int value) = 0;  // 1 forever
    virtual HRESULT STDMETHODCALLTYPE get_IterationCount(INT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IterationCount(INT32 value) = 0;
};
struct IVector3KeyFrameAnimation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE InsertKeyFrame(float at, N::Vector3 value) = 0;
    virtual HRESULT STDMETHODCALLTYPE InsertKeyFrameWithEasingFunction(float at, N::Vector3 value, C::ICompositionEasingFunction* easing) = 0;
};
struct ICompositor2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Slot6() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot7() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot8() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot9() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot10() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot11() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot12() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot13() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot14() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot15() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot16() = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateStepEasingFunction(IUnknown** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateStepEasingFunctionWithStepCount(INT32 count, IUnknown** result) = 0;
};

// Moves `visual` from `from` to `to` (pixels) again and again, `seconds` a time; `steps` > 0 in that many jumps.
// False when Windows does not offer it.
bool Slide(C::IVisual* visual, N::Vector3 from, N::Vector3 to, double seconds, int steps = 0);
// Stops what Slide started; the visual stays where its Offset says.
void StopSlide(C::IVisual* visual);

}  // namespace otb::wc
