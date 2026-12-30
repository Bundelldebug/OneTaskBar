#pragma once
#include <windows.h>
#include <inspectable.h>
#include <windows.ui.composition.h>
#include <windows.ui.composition.interop.h>

#include "core/Com.h"
#include "gfx/Graphics.h"

// Windows.UI.Composition from C++ without C++/WinRT. MinGW's headers carry the base interfaces (ICompositor, visuals,
// brushes, animations) but not the ones below, so these are declared here from the Windows SDK's
// windows.ui.composition.idl and windows.ui.composition.interop.h. Order and IIDs must match the SDK exactly: each
// method is a vtable slot. Placeholders keep the slots of methods this app does not call.
namespace otb::wc {

namespace C = ABI::Windows::UI::Composition;
namespace N = ABI::Windows::Foundation::Numerics;

// {29E691FA-4567-4DCA-B319-D0F207EB6807}
struct ICompositorDesktopInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateDesktopWindowTarget(HWND window, BOOL topmost, IUnknown** target) = 0;
    virtual HRESULT STDMETHODCALLTYPE EnsureOnThread(DWORD thread) = 0;
};
// {FD04E6E3-FE0C-4C3C-AB19-A07601A576EE}
struct ICompositionDrawingSurfaceInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE BeginDraw(const RECT* update, REFIID iid, void** object, POINT* offset) = 0;
    virtual HRESULT STDMETHODCALLTYPE EndDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE Resize(SIZE pixels) = 0;
    virtual HRESULT STDMETHODCALLTYPE Scroll(const RECT* scroll, const RECT* clip, int x, int y) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResumeDraw() = 0;
    virtual HRESULT STDMETHODCALLTYPE SuspendDraw() = 0;
};
// IIDs and slot orders below were read from the system's Windows.UI.winmd / Windows.Foundation.winmd with Windows
// PowerShell 5.1 reflection on 2026-11-27, not typed from memory (an ICompositor2 IID typed from memory was wrong).
// {C9DD8EF0-6EB1-4E3C-A658-675D9C64D4AB}
struct ICompositor3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateHostBackdropBrush(IUnknown**) = 0;
};
// {48EA31AD-7FCD-4076-A79C-90CC4B852C9B}: slots 6-16 are not used here; 17 is CreatePathGeometry(CompositionPath).
struct ICompositor5 : IInspectable {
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
    virtual HRESULT STDMETHODCALLTYPE CreatePathGeometry(IUnknown** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreatePathGeometryWithPath(IUnknown* path, IUnknown** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot18() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot19() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot20() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot21() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot22() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot23() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot24() = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestCommitAsync(IUnknown** action) = 0;
};
// {7A38B2BD-CEC8-4EEB-830F-D8D07AEDEBC3}
struct ICompositor6 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateGeometricClip(IUnknown** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateGeometricClipWithGeometry(IUnknown* geometry, IUnknown** result) = 0;
};
// {0B6A417E-2C77-4C23-AF5E-6304C147BB61}
struct ICompositionPathGeometry : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Path(IUnknown** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Path(IUnknown* value) = 0;
};
// {9C1E8C6A-0F33-4751-9437-EB3FB9D3AB07}
struct ICompositionPathFactory : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(IInspectable* source, IUnknown** result) = 0;
};
// {0657AF73-53FD-47CF-84FF-C8492D2A80A3} (windows.graphics.interop.h)
struct IGeometrySource2DInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetGeometry(ID2D1Geometry** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetGeometryUsingFactory(ID2D1Factory* factory, ID2D1Geometry** value) = 0;
};

extern const IID IID_CompositorDesktopInterop, IID_DrawingSurfaceInterop, IID_Compositor3, IID_Compositor5, IID_Compositor6,
    IID_PathGeometry, IID_PathFactory, IID_GeometrySource2D, IID_GeometrySource2DInterop, IID_CompositionGeometry, IID_CompositionClip;

// The compositor for the UI thread, its dispatcher queue and a graphics device on the shared Direct2D device.
class Compositor {
public:
    static Compositor& Instance();
    void Create();
    void Release();
    C::ICompositor* Get() const { return compositor.Get(); }
    C::ICompositionGraphicsDevice* Device() const { return device.Get(); }
    // Gives back what the compositor keeps for drawing surfaces that are no longer being drawn.
    // Hands what was drawn and moved so far to the desktop compositor without waiting for the message loop.
    void CommitNow();
    void Trim();
    // A brush that blurs whatever is behind the window (the system host backdrop), or null where unsupported.
    // It only blurs when used directly on a visual: inside a mask brush it shows the backdrop unblurred.
    Com<C::ICompositionBrush> HostBackdrop();
    // An anti-aliased clip in the shape of a Direct2D geometry (in the visual's pixels), for the visual's Clip.
    Com<C::ICompositionClip> GeometryClip(ID2D1Geometry* geometry);

private:
    Compositor() = default;
    Com<IUnknown> queue;
    Com<C::ICompositor> compositor;
    Com<C::ICompositionGraphicsDevice> device;
    Com<ICompositionPathFactory> pathFactory;
};

}  // namespace otb::wc
