#include "system/AudioWatcher.h"

#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace {

// Volume callbacks arrive on a Core Audio thread; they only post a message.
class VolumeCallback : public IAudioEndpointVolumeCallback {
public:
    explicit VolumeCallback(HWND target) : target(target) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = --references;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioEndpointVolumeCallback)) {
            *result = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override {
        if (data) PostMessageW(target, AudioWatcher::kVolumeMessage, WPARAM(std::lround(data->fMasterVolume * 100)), data->bMuted ? 1 : 0);
        return S_OK;
    }

private:
    std::atomic<ULONG> references{1};
    HWND target;
};

class DeviceCallback : public IMMNotificationClient {
public:
    explicit DeviceCallback(HWND target) : target(target) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = --references;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *result = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eMultimedia) PostMessageW(target, AudioWatcher::kDeviceMessage, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    std::atomic<ULONG> references{1};
    HWND target;
};

}  // namespace

struct AudioWatcher::Impl {
    HWND target;
    Com<IMMDeviceEnumerator> devices;
    Com<IAudioEndpointVolume> endpoint;
    VolumeCallback* volume = nullptr;
    DeviceCallback* device = nullptr;
};

AudioWatcher::AudioWatcher(HWND target) : impl(new Impl{target}) {
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator),
                                impl->devices.PutVoid()))) {
        Log("audio", "no device enumerator");
        return;
    }
    impl->device = new DeviceCallback(target);
    impl->devices->RegisterEndpointNotificationCallback(impl->device);
    Rebind();
}

AudioWatcher::~AudioWatcher() {
    if (impl->endpoint && impl->volume) impl->endpoint->UnregisterControlChangeNotify(impl->volume);
    if (impl->devices && impl->device) impl->devices->UnregisterEndpointNotificationCallback(impl->device);
    if (impl->volume) impl->volume->Release();
    if (impl->device) impl->device->Release();
}

void AudioWatcher::Rebind() {
    if (impl->endpoint && impl->volume) impl->endpoint->UnregisterControlChangeNotify(impl->volume);
    impl->endpoint.Reset();
    if (!impl->devices) return;
    Com<IMMDevice> device;
    if (FAILED(impl->devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device.Put()))) return;
    if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, impl->endpoint.PutVoid()))) return;
    if (!impl->volume) impl->volume = new VolumeCallback(impl->target);
    impl->endpoint->RegisterControlChangeNotify(impl->volume);
}

bool AudioWatcher::Read(int& volume, bool& muted) const {
    if (!impl->endpoint) return false;
    float level = 0;
    BOOL mute = FALSE;
    if (FAILED(impl->endpoint->GetMasterVolumeLevelScalar(&level)) || FAILED(impl->endpoint->GetMute(&mute))) return false;
    volume = int(std::lround(level * 100));
    muted = mute != FALSE;
    return true;
}

void AudioWatcher::SetVolume(int volume) {
    if (!impl->endpoint) return;
    impl->endpoint->SetMasterVolumeLevelScalar(std::clamp(volume, 0, 100) / 100.f, nullptr);
}

void AudioWatcher::SetMuted(bool muted) {
    if (impl->endpoint) impl->endpoint->SetMute(muted, nullptr);
}

std::wstring AudioWatcher::DeviceName() const {
    if (!impl->devices) return {};
    Com<IMMDevice> device;
    if (FAILED(impl->devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device.Put()))) return {};
    Com<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, store.Put()))) return {};
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring name;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal) name = value.pwszVal;
    PropVariantClear(&value);
    return name;
}

}  // namespace otb
