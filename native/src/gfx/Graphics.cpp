#include "gfx/Graphics.h"

#include "core/Log.h"

namespace otb {

Graphics& Graphics::Instance() {
    static Graphics graphics;
    return graphics;
}

void Graphics::Create() {
    composition.Reset();
    d2dDevice.Reset();
    dxgi.Reset();
    d3d.Reset();
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    // BGRA support is what Direct2D needs on the device. WARP keeps the app working where the GPU device cannot start.
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   ARRAYSIZE(levels), D3D11_SDK_VERSION, d3d.Put(), nullptr, nullptr);
    if (FAILED(hr)) {
        Log("graphics", "hardware device failed, using WARP");
        Check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                ARRAYSIZE(levels), D3D11_SDK_VERSION, d3d.Put(), nullptr, nullptr),
              "D3D11CreateDevice");
    }
    dxgi = d3d.As<IDXGIDevice>();
    if (!dxgi) throw HrError{E_NOINTERFACE, "IDXGIDevice"};
    if (!d2dFactory) {
        D2D1_FACTORY_OPTIONS options{};
        Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options, d2dFactory.PutVoid()),
              "D2D1CreateFactory");
    }
    Check(d2dFactory->CreateDevice(dxgi.Get(), d2dDevice.Put()), "ID2D1Factory1::CreateDevice");
    if (!write)
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write.Put())),
              "DWriteCreateFactory");
    if (!wic)
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()),
              "WIC factory");
    Check(DCompositionCreateDevice2(d2dDevice.Get(), __uuidof(IDCompositionDesktopDevice), composition.PutVoid()),
          "DCompositionCreateDevice2");
}

void Graphics::Release() {
    composition.Reset();
    wic.Reset();
    write.Reset();
    d2dDevice.Reset();
    d2dFactory.Reset();
    dxgi.Reset();
    d3d.Reset();
}

bool Graphics::Lost() const {
    return d3d && d3d->GetDeviceRemovedReason() != S_OK;
}

}  // namespace otb
