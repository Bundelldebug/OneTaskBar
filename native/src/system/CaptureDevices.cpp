#include "system/CaptureDevices.h"

#include <filesystem>
#include <fstream>

#include "core/Json.h"
#include "core/Log.h"

namespace otb {
namespace {
constexpr ULONGLONG kListAnyway = 60000;  // should a notice ever be lost
}

// Called on a Core Audio thread, which only leaves word.
class CaptureDevices::Notice : public IMMNotificationClient {
public:
    std::atomic<bool> changed{true};

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --references;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (iid != __uuidof(IUnknown) && iid != __uuidof(IMMNotificationClient)) {
            *result = nullptr;
            return E_NOINTERFACE;
        }
        *result = static_cast<IMMNotificationClient*>(this);
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return Say(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return Say(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return Say(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    HRESULT Say() {
        changed = true;
        return S_OK;
    }
    std::atomic<ULONG> references{1};
};

CaptureDevices::CaptureDevices() = default;
CaptureDevices::~CaptureDevices() {
    if (devices && notice) devices->UnregisterEndpointNotificationCallback(notice.Get());
}

bool CaptureDevices::List() {
    if (!devices) {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), devices.PutVoid()))) return false;
        *notice.Put() = new Notice;
        if (FAILED(devices->RegisterEndpointNotificationCallback(notice.Get()))) notice.Reset();
    }
    // Before the reading: what changes during it is read next time.
    if (notice) notice->changed = false;
    managers.clear();
    listed = GetTickCount64();
    ++lists;
    Com<IMMDeviceCollection> active;
    UINT count = 0;
    if (FAILED(devices->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, active.Put())) || FAILED(active->GetCount(&count))) return false;
    bool complete = true;
    for (UINT i = 0; i < count; ++i) {
        Com<IMMDevice> device;
        Com<IAudioSessionManager2> manager;
        if (SUCCEEDED(active->Item(i, device.Put())) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr, manager.PutVoid())))
            managers.push_back(std::move(manager));
        else
            complete = false;
    }
    return complete;
}

std::vector<Com<IAudioSessionEnumerator>> CaptureDevices::Sessions() {
    bool sound = true;
    if (!devices || !notice || notice->changed || GetTickCount64() - listed >= kListAnyway) sound = List();
    std::vector<Com<IAudioSessionEnumerator>> found;
    for (auto& manager : managers) {
        Com<IAudioSessionEnumerator> sessions;
        if (SUCCEEDED(manager->GetSessionEnumerator(sessions.Put()))) found.push_back(std::move(sessions));
        else sound = false;
    }
    // A device that does not answer, or the audio service started anew: from the beginning next time.
    if (!sound) {
        if (devices && notice) devices->UnregisterEndpointNotificationCallback(notice.Get());
        managers.clear();
        notice.Reset();
        devices.Reset();
    }
    return found;
}

// Reads this PC's list only; no device is opened, recorded from or changed.
bool CaptureDevices::Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    const auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        CaptureDevices looked;
        const size_t first = looked.Sessions().size();
        for (int i = 0; i < 20; ++i) check(L"A further look sees the same devices", looked.Sessions().size() == first);
        // Without the audio service (a bare server) nothing can be kept.
        if (looked.notice) {
            check(L"Twenty looks list the devices once", looked.Lists() == 1);
            looked.notice->OnDeviceStateChanged(L"made up", DEVICE_STATE_UNPLUGGED);
            looked.Sessions();
            looked.Sessions();
            check(L"A device that came or went has them listed again, once", looked.Lists() == 2);
            looked.listed -= kListAnyway;
            looked.Sessions();
            check(L"and so does a minute", looked.Lists() == 3);
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    std::ofstream(std::filesystem::path(DataFolder()) / L"capture-devices.json", std::ios::binary) << report.Serialize();
    return passed;
}

}  // namespace otb
