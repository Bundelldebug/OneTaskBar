#include "system/AudioWatcher.h"

#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include "core/Json.h"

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
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        PostMessageW(target, AudioWatcher::kDeviceMessage, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY key) override {
        if (IsEqualPropertyKey(key, PKEY_Device_FriendlyName)) PostMessageW(target, AudioWatcher::kDeviceMessage, 0, 0);
        return S_OK;
    }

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
    std::wstring name;
    unsigned nameReads = 0;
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
    impl->name.clear();
    if (!impl->devices) return;
    Com<IMMDevice> device;
    if (FAILED(impl->devices->GetDefaultAudioEndpoint(eRender, eMultimedia, device.Put()))) return;
    ++impl->nameReads;
    Com<IPropertyStore> store;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, store.Put()))) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal) impl->name = value.pwszVal;
        PropVariantClear(&value);
    }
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

std::wstring AudioWatcher::DeviceName() const { return impl->name; }

void AudioWatcher::ExerciseCacheReader(auto& check, HWND& window) {
    AudioWatcher reader(window);
    const auto name = reader.DeviceName();
    const auto reads = reader.impl->nameReads;
    bool same = true;
    for (int i = 0; i < 50000; ++i) same = same && reader.DeviceName() == name;
    check(L"50000 frame reads do not reopen the endpoint or property store", same && reader.impl->nameReads == reads && reads <= 1);
    if (reader.impl->device) {
        reader.impl->device->OnPropertyValueChanged(L"inert fixture ID", PKEY_Device_FriendlyName);
        MSG message{};
        const bool event = PeekMessageW(&message, window, kDeviceMessage, kDeviceMessage, PM_REMOVE) != FALSE;
        check(L"Friendly-name change queues a refresh instead of polling", event);
        if (event) reader.Rebind();
        check(L"Owned rebind refreshes metadata once", reader.impl->nameReads == reads + (reader.impl->endpoint ? 1 : 0));
        check(L"Rebind retains actual default name", reader.DeviceName() == name);
        reader.impl->device->OnDefaultDeviceChanged(eCapture, eMultimedia, L"inert fixture ID");
        check(L"Capture-device event does not refresh render metadata", !PeekMessageW(&message, window, kDeviceMessage, kDeviceMessage, PM_REMOVE));
    }
    reader.impl->name.clear();
    check(L"No endpoint name is represented by an empty caption", reader.DeviceName().empty());
}

bool AudioWatcher::CheckCache() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.AudioCacheFixture";
    RegisterClassW(&type);
    HWND window = CreateWindowW(type.lpszClassName, L"Owned audio metadata fixture", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    check(L"Owned notification target created", window != nullptr);
    {
        ExerciseCacheReader(check, window);
    }
    DestroyWindow(window);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Read-only current endpoint and synthetic own callback; no volume, mute or device changes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"audio-cache.json", std::ios::binary) << report.Serialize();
    return passed;
}

}  // namespace otb
