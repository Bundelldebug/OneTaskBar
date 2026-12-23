#pragma once
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <d2d1helper.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wincodec.h>

#include "core/Com.h"

namespace otb {

// The one set of devices every native surface draws with: a hardware D3D11 device, the Direct2D device on it,
// DirectWrite and WIC factories, and a DirectComposition desktop device created from the Direct2D device so a
// composition surface hands out a ready Direct2D context in BeginDraw.
class Graphics {
public:
    static Graphics& Instance();

    // `patient` after a lost device: a driver being replaced takes some seconds before the hardware is back.
    void Create(bool patient = false);
    // A few seconds after a window goes away (the last call counts), hands back the working memory the GPU driver and
    // the compositor built up while drawing it; both rebuild it as they need it.
    void RestSoon();
    // Drops every device and factory; called before CoUninitialize so nothing is released after COM is gone.
    void Release();
    // True after the GPU device was lost (driver update, TDR); every surface must be rebuilt then.
    bool Lost() const;

    ID2D1Factory1* D2DFactory() const { return d2dFactory.Get(); }
    IDWriteFactory* Write() const { return write.Get(); }
    IWICImagingFactory* Wic() const { return wic.Get(); }
    IDCompositionDesktopDevice* Composition() const { return composition.Get(); }
    ID2D1Device* D2D() const { return d2dDevice.Get(); }

private:
    Graphics() = default;
    void Rest();
    Com<ID3D11Device> d3d;
    Com<IDXGIDevice> dxgi;
    Com<ID2D1Factory1> d2dFactory;
    Com<ID2D1Device> d2dDevice;
    Com<IDWriteFactory> write;
    Com<IWICImagingFactory> wic;
    Com<IDCompositionDesktopDevice> composition;
};

}  // namespace otb
