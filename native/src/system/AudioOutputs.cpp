#include "system/AudioOutputs.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

#include "core/Com.h"

namespace otb {

namespace policy {

// The undocumented IPolicyConfig (Windows 7 and later) the C# app uses: ten methods, then SetDefaultEndpoint.
const CLSID CLSID_PolicyConfigClient = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
const IID IID_PolicyConfig = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};

struct IPolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Reserved0() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved1() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved2() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved3() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved4() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved5() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved6() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved7() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved8() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved9() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(LPCWSTR id, ERole role) = 0;
};

}  // namespace policy

std::vector<OutputDevice> AudioOutputs() {
    std::vector<OutputDevice> result;
    Com<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), enumerator.PutVoid()))) return result;
    std::wstring current;
    Com<IMMDevice> active;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, active.Put())) && active) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(active->GetId(&id))) current = id;
        CoTaskMemFree(id);
    }
    Com<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.Put()))) return result;
    UINT count = 0;
    collection->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        if (FAILED(collection->Item(i, device.Put()))) continue;
        OutputDevice output;
        LPWSTR id = nullptr;
        if (SUCCEEDED(device->GetId(&id))) output.id = id;
        CoTaskMemFree(id);
        output.name = L"오디오 출력";
        Com<IPropertyStore> store;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, store.Put()))) {
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) output.name = value.pwszVal;
            PropVariantClear(&value);
        }
        output.current = output.id == current;
        result.push_back(output);
    }
    return result;
}

bool SetAudioOutput(const std::wstring& id) {
    Com<policy::IPolicyConfig> config;
    if (FAILED(CoCreateInstance(policy::CLSID_PolicyConfigClient, nullptr, CLSCTX_ALL, policy::IID_PolicyConfig, config.PutVoid()))) return false;
    bool done = true;
    for (int role = 0; role < 3; ++role)
        if (FAILED(config->SetDefaultEndpoint(id.c_str(), ERole(role)))) done = false;
    return done;
}

}  // namespace otb
