#include "gfx/BackdropEffect.h"

#include <d2d1effects.h>
#include <roapi.h>
#include <windows.foundation.h>
#include <windows.graphics.effects.h>
#include <winstring.h>

#include <algorithm>
#include <list>
#include <utility>

#include "core/Log.h"

// Named, not anonymous: GCC devirtualises calls through COM interfaces it believes are local to this file.
namespace otb::wc::effects {

namespace E = ABI::Windows::Graphics::Effects;
namespace F = ABI::Windows::Foundation;

// windows.graphics.effects.interop.h
struct IGraphicsEffectD2D1Interop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetEffectId(GUID* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR name, UINT* index, int* mapping) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* count) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UINT index, F::IPropertyValue** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSource(UINT index, E::IGraphicsEffectSource** source) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* count) = 0;
};
const IID IID_Interop = {0x2FC57384, 0xA068, 0x44D7, {0xA3, 0x31, 0x30, 0x98, 0x2F, 0xCF, 0x71, 0x77}};
// Read from Windows.UI.winmd: ICompositionEffectSourceParameterFactory.
struct ISourceParameterFactory : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(HSTRING name, IInspectable** result) = 0;
};
const IID IID_SourceParameterFactory = {0xB3D9F276, 0xABA3, 0x4724, {0xAC, 0xF3, 0xD0, 0x39, 0x74, 0x64, 0xDB, 0x1C}};

// A D2D effect description: its CLSID, its property values and the one effect or parameter it reads.
class Effect final : public E::IGraphicsEffect, public E::IGraphicsEffectSource, public IGraphicsEffectD2D1Interop {
public:
    struct Value {
        enum Kind { Number, Whole, Truth, Matrix } kind;
        float number;
        const float* matrix = nullptr;  // 20 values
    };
    // `label` must differ between the effects of one graph.
    Effect(const wchar_t* label, const GUID& id, const Value* values, UINT count, E::IGraphicsEffectSource* input) : label(label), id(id), count(count) {
        for (UINT i = 0; i < count && i < 4; ++i) properties[i] = values[i];
        source = input;
        source->AddRef();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IInspectable) || iid == __uuidof(E::IGraphicsEffect))
            *object = static_cast<E::IGraphicsEffect*>(this);
        else if (iid == __uuidof(E::IGraphicsEffectSource))
            *object = static_cast<E::IGraphicsEffectSource*>(this);
        else if (iid == IID_Interop)
            *object = static_cast<IGraphicsEffectD2D1Interop*>(this);
        else {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&references)); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG left = InterlockedDecrement(&references);
        if (!left) delete this;
        return ULONG(left);
    }
    HRESULT STDMETHODCALLTYPE GetIids(ULONG* total, IID** iids) override {
        *total = 0;
        *iids = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING* name) override {
        *name = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTrustLevel(TrustLevel* level) override {
        *level = BaseTrust;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Name(HSTRING* name) override { return WindowsCreateString(label, UINT32(wcslen(label)), name); }
    HRESULT STDMETHODCALLTYPE put_Name(HSTRING) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetEffectId(GUID* result) override {
        *result = id;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNamedPropertyMapping(LPCWSTR, UINT*, int*) override { return E_INVALIDARG; }
    HRESULT STDMETHODCALLTYPE GetPropertyCount(UINT* result) override {
        *result = count;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(UINT index, F::IPropertyValue** value) override {
        if (index >= count) return E_BOUNDS;
        HSTRING_HEADER header;
        HSTRING name;
        const wchar_t* className = L"Windows.Foundation.PropertyValue";
        WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name);
        Com<F::IPropertyValueStatics> factory;
        HRESULT hr = RoGetActivationFactory(name, __uuidof(F::IPropertyValueStatics), factory.PutVoid());
        if (FAILED(hr)) return hr;
        Com<IInspectable> boxed;
        const Value& property = properties[index];
        switch (property.kind) {
        case Value::Whole:
            hr = factory->CreateUInt32(UINT32(property.number), boxed.Put());
            break;
        case Value::Truth:
            hr = factory->CreateBoolean(property.number != 0, boxed.Put());
            break;
        case Value::Matrix:
            hr = factory->CreateSingleArray(20, const_cast<float*>(property.matrix), boxed.Put());
            break;
        default:
            hr = factory->CreateSingle(property.number, boxed.Put());
        }
        if (FAILED(hr)) return hr;
        return boxed->QueryInterface(__uuidof(F::IPropertyValue), reinterpret_cast<void**>(value));
    }
    HRESULT STDMETHODCALLTYPE GetSource(UINT index, E::IGraphicsEffectSource** result) override {
        if (index) return E_BOUNDS;
        source->AddRef();
        *result = source;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSourceCount(UINT* result) override {
        *result = 1;
        return S_OK;
    }

private:
    ~Effect() { source->Release(); }
    LONG references = 1;
    const wchar_t* label;
    GUID id;
    Value properties[4]{};
    UINT count;
    E::IGraphicsEffectSource* source;
};

Com<C::ICompositionEffectFactory> Factory(float blur, float saturation) {
    Com<C::ICompositionEffectFactory> result;
    HSTRING_HEADER header, nameHeader;
    HSTRING className, parameterName;
    const wchar_t* parameterClass = L"Windows.UI.Composition.CompositionEffectSourceParameter";
    WindowsCreateStringReference(parameterClass, UINT32(wcslen(parameterClass)), &header, &className);
    WindowsCreateStringReference(L"Backdrop", 8, &nameHeader, &parameterName);
    Com<ISourceParameterFactory> parameters;
    Com<IInspectable> parameter;
    Com<E::IGraphicsEffectSource> input;
    if (FAILED(RoGetActivationFactory(className, IID_SourceParameterFactory, parameters.PutVoid())) ||
        FAILED(parameters->Create(parameterName, parameter.Put())) || FAILED(parameter->QueryInterface(__uuidof(E::IGraphicsEffectSource), input.PutVoid())))
        return result;
    // GaussianBlur: standard deviation, balanced optimisation, hard border.
    // speed optimisation (the blur runs on a reduced copy), and no blur pass at all when none is asked for —
    // the host backdrop comes already blurred by the compositor, and a second full blur under every always-visible
    // piece was redone by DWM on each frame of anything moving behind (a video), slowing the whole PC.
    const Effect::Value soft[] = {{Effect::Value::Number, blur}, {Effect::Value::Whole, 0}, {Effect::Value::Whole, 1}};
    Effect* blurred = blur > .5f ? new Effect(L"Soft", CLSID_D2D1GaussianBlur, soft, 3, input.Get()) : nullptr;
    // The saturation lift as a colour matrix: D2D1Saturation takes 0..1 when built, and C# animates it past 1.
    const float r = .213f * (1 - saturation), g = .715f * (1 - saturation), b = .072f * (1 - saturation);
    const float matrix[20] = {r + saturation, r, r, 0, g, g + saturation, g, 0, b, b, b + saturation, 0, 0, 0, 0, 1, 0, 0, 0, 0};
    // The matrix, premultiplied alpha, clamped output.
    const Effect::Value lift[] = {{Effect::Value::Matrix, 0, matrix}, {Effect::Value::Whole, 1}, {Effect::Value::Truth, 1}};
    Effect* vivid = new Effect(L"Vivid", CLSID_D2D1ColorMatrix, lift, 3,
                               blurred ? static_cast<E::IGraphicsEffectSource*>(blurred) : input.Get());
    HRESULT hr = Compositor::Instance().Get()->CreateEffectFactory(static_cast<E::IGraphicsEffect*>(vivid), result.Put());
    if (FAILED(hr)) Log("composition", "effect factory hr=" + std::to_string(long(hr)));
    vivid->Release();
    if (blurred) blurred->Release();
    return result;
}

}  // namespace otb::wc::effects

namespace otb::wc {

namespace {
struct FactoryEntry {
    std::pair<int, int> key;
    Com<C::ICompositionEffectFactory> factory;
};
// Composition surfaces use this on the UI thread. Brushes keep their own graph alive after an entry is evicted.
std::list<FactoryEntry> factories;
constexpr size_t kFactoryLimit = 8;
}

void ClearBackdropFactories() {
    factories.clear();
}

size_t BackdropFactoryCount() {
    return factories.size();
}

Com<C::ICompositionBrush> VividBackdrop(C::ICompositionBrush* backdrop, float blur, float saturation) {
    Com<C::ICompositionBrush> result;
    if (!backdrop)
        return result;
    auto key = std::make_pair(int(blur * 10), int(saturation * 100));
    auto found = std::find_if(factories.begin(), factories.end(), [&](const FactoryEntry& entry) { return entry.key == key; });
    if (found == factories.end()) {
        auto factory = effects::Factory(blur, saturation);
        if (!factory)
            return result;
        factories.push_front({key, std::move(factory)});
        if (factories.size() > kFactoryLimit)
            factories.pop_back();
    } else {
        factories.splice(factories.begin(), factories, found);
    }
    Com<C::ICompositionEffectBrush> brush;
    if (FAILED(factories.front().factory->CreateBrush(brush.Put())))
        return result;
    HSTRING_HEADER header;
    HSTRING name;
    WindowsCreateStringReference(L"Backdrop", 8, &header, &name);
    if (FAILED(brush->SetSourceParameter(name, backdrop))) return result;
    brush->QueryInterface(__uuidof(C::ICompositionBrush), result.PutVoid());
    return result;
}

}  // namespace otb::wc
