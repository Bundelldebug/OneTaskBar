#include "gfx/Graphics.h"
#include "gfx/GradientStops.h"

#include <dxgi1_3.h>

#include "core/Log.h"
#include "settings/SettingsArt.h"
#include "shell/IconLoader.h"
#include "shell/Icons.h"
#include "gfx/WinComp.h"
#include "gfx/BackdropEffect.h"
#include "ui/BudsSymbol.h"
#include "ui/BlurIn.h"
#include "ui/Draw.h"
#include "ui/Material.h"
#include "ui/OutputIcons.h"

namespace otb {

Graphics& Graphics::Instance() {
    static Graphics graphics;
    return graphics;
}

void Graphics::Create(bool patient) {
    composition.Reset();
    d2dDevice.Reset();
    dxgi.Reset();
    d3d.Reset();
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    // BGRA support is what Direct2D needs on the device. WARP keeps the app working where the GPU device cannot start.
    // The driver's own worker threads are for games: small surfaces a few times a second only pay for waking them.
    constexpr UINT kDevice = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    auto hardware = [&] {
        return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, kDevice, levels, ARRAYSIZE(levels),
                                 D3D11_SDK_VERSION, d3d.Put(), nullptr, nullptr);
    };
    HRESULT hr = hardware();
    for (int waited = 0; patient && FAILED(hr) && waited < 15000; waited += 500) {
        Sleep(500);
        hr = hardware();
    }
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

namespace {
UINT_PTR restTimer = 0;
}

void Graphics::RestSoon() {
    if (restTimer) KillTimer(nullptr, restTimer);
    restTimer = SetTimer(nullptr, 0, 4000, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        restTimer = 0;
        Graphics::Instance().Rest();
    });
}

void Graphics::Rest() {
    if (!d3d) return;
    Icons::ReleaseIdle();
    draw::ForgetText();
    // What Direct2D and the heaps keep for later goes back to Windows too: after a panel the app is as light as before it.
    if (d2dDevice) d2dDevice->ClearResources(0);
    wc::Compositor::Instance().Trim();
    Com<ID3D11DeviceContext> context;
    d3d->GetImmediateContext(context.Put());
    if (context) {
        context->ClearState();
        context->Flush();
    }
    if (Com<IDXGIDevice3> three = d3d.As<IDXGIDevice3>()) three->Trim();
    struct {
        DWORD version = 1, flags = 0;
    } optimize;
    constexpr auto kOptimizeResources = static_cast<HEAP_INFORMATION_CLASS>(3);  // HeapOptimizeResources
    HeapSetInformation(nullptr, kOptimizeResources, &optimize, sizeof(optimize));
}

void Graphics::Release() {
    if (restTimer) {
        KillTimer(nullptr, restTimer);
        restTimer = 0;
    }
    icon_loader::Stop();
    settings::ReleaseArt();
    ReleaseOutputBuds();
    output_icons::Release();
    blur_in::Release();
    draw::ForgetText();
    gradient::Release();
    wc::ClearBackdropFactories();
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
