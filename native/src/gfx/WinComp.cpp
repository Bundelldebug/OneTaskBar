#include "gfx/WinComp.h"

#include <dispatcherqueue.h>
#include <roapi.h>
#include <winstring.h>

#include "core/Log.h"
#include "gfx/Graphics.h"
#include "gfx/BackdropEffect.h"

// ICompositionGraphicsDevice3, which MinGW's headers only name. A named namespace: GCC devirtualises calls through
// interfaces declared in an anonymous one.
namespace otb::wc::graphics3 {
struct ICompositionGraphicsDevice3 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateMipmapSurface(SIZE size, int format, int alpha, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE Trim() = 0;
};
const IID kDevice3 = {0x37F67514, 0xD3EF, 0x49D1, {0xB6, 0x9D, 0x0D, 0x8E, 0xAB, 0xEB, 0x36, 0x26}};
}  // namespace otb::wc::graphics3

namespace otb::wc {

// From the Windows SDK interop headers (these are classic COM interfaces, not in winmd).
const IID IID_CompositorDesktopInterop = {0x29E691FA, 0x4567, 0x4DCA, {0xB3, 0x19, 0xD0, 0xF2, 0x07, 0xEB, 0x68, 0x07}};
const IID IID_DrawingSurfaceInterop = {0xFD04E6E3, 0xFE0C, 0x4C3C, {0xAB, 0x19, 0xA0, 0x76, 0x01, 0xA5, 0x76, 0xEE}};
// Read from the system's winmd files (Windows PowerShell 5.1 reflection), not typed from memory.
const IID IID_Compositor3 = {0xC9DD8EF0, 0x6EB1, 0x4E3C, {0xA6, 0x58, 0x67, 0x5D, 0x9C, 0x64, 0xD4, 0xAB}};
const IID IID_Compositor5 = {0x48EA31AD, 0x7FCD, 0x4076, {0xA7, 0x9C, 0x90, 0xCC, 0x4B, 0x85, 0x2C, 0x9B}};
const IID IID_Compositor6 = {0x7A38B2BD, 0xCEC8, 0x4EEB, {0x83, 0x0F, 0xD8, 0xD0, 0x7A, 0xED, 0xEB, 0xC3}};
const IID IID_PathGeometry = {0x0B6A417E, 0x2C77, 0x4C23, {0xAF, 0x5E, 0x63, 0x04, 0xC1, 0x47, 0xBB, 0x61}};
const IID IID_PathFactory = {0x9C1E8C6A, 0x0F33, 0x4751, {0x94, 0x37, 0xEB, 0x3F, 0xB9, 0xD3, 0xAB, 0x07}};
const IID IID_GeometrySource2D = {0xCAFF7902, 0x670C, 0x4181, {0xA6, 0x24, 0xDA, 0x97, 0x72, 0x03, 0xB8, 0x45}};
const IID IID_GeometrySource2DInterop = {0x0657AF73, 0x53FD, 0x47CF, {0x84, 0xFF, 0xC8, 0x49, 0x2D, 0x2A, 0x80, 0xA3}};
const IID IID_CompositionGeometry = {0xE985217C, 0x6A17, 0x4207, {0xAB, 0xD8, 0x5F, 0xD3, 0xDD, 0x61, 0x2A, 0x9D}};
const IID IID_CompositionClip = {0x1CCD2A52, 0xCFC7, 0x4ACE, {0x99, 0x83, 0x14, 0x6B, 0xB8, 0xEB, 0x6A, 0x3C}};

namespace {

// Hands a Direct2D geometry to Windows.UI.Composition as a Windows.Graphics.IGeometrySource2D.
class GeometrySource : public IInspectable, public IGeometrySource2DInterop {
public:
    explicit GeometrySource(ID2D1Geometry* geometry) : geometry(geometry) { geometry->AddRef(); }
    ~GeometrySource() { geometry->Release(); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IInspectable) || iid == IID_GeometrySource2D) {
            *result = static_cast<IInspectable*>(this);
        } else if (iid == IID_GeometrySource2DInterop) {
            *result = static_cast<IGeometrySource2DInterop*>(this);
        } else {
            *result = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE GetIids(ULONG* count, IID** iids) override {
        *count = 1;
        *iids = static_cast<IID*>(CoTaskMemAlloc(sizeof(IID)));
        if (!*iids) return E_OUTOFMEMORY;
        (*iids)[0] = IID_GeometrySource2D;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING* name) override {
        const wchar_t* text = L"Windows.Graphics.IGeometrySource2D";
        return WindowsCreateString(text, UINT32(wcslen(text)), name);
    }
    HRESULT STDMETHODCALLTYPE GetTrustLevel(TrustLevel* level) override {
        *level = BaseTrust;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetGeometry(ID2D1Geometry** value) override {
        geometry->AddRef();
        *value = geometry;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE TryGetGeometryUsingFactory(ID2D1Factory*, ID2D1Geometry** value) override {
        *value = nullptr;
        return E_NOTIMPL;
    }

private:
    ID2D1Geometry* geometry;
    LONG references = 1;
};

}  // namespace

Compositor& Compositor::Instance() {
    static Compositor value;
    return value;
}

void Compositor::Create() {
    // Composition needs a dispatcher queue on this (the UI) thread; the normal message loop then serves it.
    if (!queue) {
        DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
        Check(CreateDispatcherQueueController(options, reinterpret_cast<PDISPATCHERQUEUECONTROLLER*>(queue.Put())),
              "CreateDispatcherQueueController");
    }
    HSTRING_HEADER header;
    HSTRING name;
    const wchar_t* className = L"Windows.UI.Composition.Compositor";
    Check(WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name), "class name");
    Com<IInspectable> instance;
    Check(RoActivateInstance(name, instance.Put()), "RoActivateInstance(Compositor)");
    Check(instance->QueryInterface(__uuidof(C::ICompositor), compositor.PutVoid()), "ICompositor");
    auto interop = compositor.As<C::ICompositorInterop>();
    if (!interop) throw HrError{E_NOINTERFACE, "ICompositorInterop"};
    Check(interop->CreateGraphicsDevice(Graphics::Instance().D2D(), device.Put()), "CreateGraphicsDevice");
}

void Compositor::CommitNow() {
    if (!compositor) return;
    Com<ICompositor5> fifth;
    Com<IUnknown> action;
    HRESULT hr = compositor->QueryInterface(IID_Compositor5, fifth.PutVoid());
    if (SUCCEEDED(hr)) hr = fifth->RequestCommitAsync(action.Put());
    if (FAILED(hr)) Log("composition", "RequestCommitAsync hr=" + std::to_string(long(hr)));
}

void Compositor::Trim() {
    graphics3::ICompositionGraphicsDevice3* three = nullptr;
    if (device && SUCCEEDED(device->QueryInterface(graphics3::kDevice3, reinterpret_cast<void**>(&three))) && three) {
        three->Trim();
        three->Release();
    }
}

void Compositor::Release() {
    ClearBackdropFactories();
    pathFactory.Reset();
    device.Reset();
    compositor.Reset();
    queue.Reset();
}

Com<C::ICompositionBrush> Compositor::HostBackdrop() {
    Com<C::ICompositionBrush> result;
    Com<ICompositor3> third;
    HRESULT hr = compositor->QueryInterface(IID_Compositor3, third.PutVoid());
    if (FAILED(hr)) { Log("composition", "ICompositor3 hr=" + std::to_string(long(hr))); return result; }
    Com<IUnknown> brush;
    hr = third->CreateHostBackdropBrush(brush.Put());
    if (FAILED(hr)) { Log("composition", "CreateHostBackdropBrush hr=" + std::to_string(long(hr))); return result; }
    hr = brush->QueryInterface(__uuidof(C::ICompositionBrush), result.PutVoid());
    if (FAILED(hr)) Log("composition", "backdrop as brush hr=" + std::to_string(long(hr)));
    return result;
}

Com<C::ICompositionClip> Compositor::GeometryClip(ID2D1Geometry* geometry) {
    Com<C::ICompositionClip> result;
    auto& factory = pathFactory;
    HRESULT hr = S_OK;
    if (!factory) {
        HSTRING_HEADER header;
        HSTRING name;
        const wchar_t* className = L"Windows.UI.Composition.CompositionPath";
        WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name);
        hr = RoGetActivationFactory(name, IID_PathFactory, factory.PutVoid());
        if (FAILED(hr)) { Log("composition", "CompositionPath factory hr=" + std::to_string(long(hr))); return result; }
    }
    Com<IInspectable> source(new GeometrySource(geometry));
    Com<IUnknown> path, pathGeometry, compositionGeometry, clip;
    Com<ICompositor5> fifth;
    Com<ICompositor6> sixth;
    if (FAILED(hr = factory->Create(source.Get(), path.Put())) ||
        FAILED(hr = compositor->QueryInterface(IID_Compositor5, fifth.PutVoid())) ||
        FAILED(hr = fifth->CreatePathGeometryWithPath(path.Get(), pathGeometry.Put())) ||
        FAILED(hr = pathGeometry->QueryInterface(IID_CompositionGeometry, compositionGeometry.PutVoid())) ||
        FAILED(hr = compositor->QueryInterface(IID_Compositor6, sixth.PutVoid())) ||
        FAILED(hr = sixth->CreateGeometricClipWithGeometry(compositionGeometry.Get(), clip.Put())) ||
        FAILED(hr = clip->QueryInterface(IID_CompositionClip, result.PutVoid()))) {
        Log("composition", "geometry clip hr=" + std::to_string(long(hr)));
        result.Reset();
    }
    return result;
}

}  // namespace otb::wc
