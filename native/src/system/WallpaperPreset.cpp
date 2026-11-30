#include "system/WallpaperPreset.h"

#include "system/WinRt.h"
#include "core/Json.h"
#include "core/Log.h"

#include <filesystem>
#include <fstream>

// IIDs and method order read from Windows.System.UserProfile / Windows.Storage / Windows.Foundation.winmd,
// Windows PowerShell 5.1 reflection, 2026-11-30. Match the C# WallpaperPreset's LockScreen.SetImageFileAsync.
namespace otb::wallpaper::abi {
const IID IID_StorageStatics = {0x5984C710, 0xDAF2, 0x43C8, {0x8B, 0xB4, 0xA4, 0xD3, 0xEA, 0xCF, 0xD0, 0x3F}};
const IID IID_StorageFile = {0xFA3F6186, 0x4214, 0x428C, {0xA6, 0x4C, 0x14, 0xC9, 0xAC, 0x73, 0x15, 0xEA}};
const IID IID_LockStatics = {0x3EE9D3AD, 0xB607, 0x40AE, {0xB4, 0x26, 0x76, 0x31, 0xD9, 0x82, 0x12, 0x69}};
const IID IID_AsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
struct IStorageStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetFileFromPathAsync(HSTRING path, winrt::IAsyncOperation** result) = 0;
};
struct IAsyncAction : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults() = 0;
};
struct ILockStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_OriginalImageFile(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetImageStream(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetImageFileAsync(IInspectable* file, IAsyncAction** result) = 0;
};
struct IAsyncInfo : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
}

namespace otb::wallpaper {
namespace {
HRESULT Wait(IInspectable* operation) {
    if (!operation)
        return E_POINTER;
    Com<abi::IAsyncInfo> info;
    HRESULT hr = operation->QueryInterface(abi::IID_AsyncInfo, info.PutVoid());
    if (FAILED(hr))
        return hr;
    ULONGLONG deadline = GetTickCount64() + 15000;
    int status = 0;
    while (SUCCEEDED(hr = info->get_Status(&status)) && status == 0) {
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        }
        Sleep(10);
    }
    if (FAILED(hr) || status == winrt::kCompleted)
        return hr;
    HRESULT error = E_FAIL;
    info->get_ErrorCode(&error);
    return FAILED(error) ? error : HRESULT_FROM_WIN32(ERROR_CANCELLED);
}

HRESULT File(const std::wstring& path, Com<IInspectable>& result) {
    auto factory = winrt::Statics<abi::IStorageStatics>(L"Windows.Storage.StorageFile", abi::IID_StorageStatics);
    if (!factory)
        return E_NOINTERFACE;
    HSTRING_HEADER header;
    HSTRING name;
    HRESULT hr = WindowsCreateStringReference(path.c_str(), UINT32(path.size()), &header, &name);
    if (FAILED(hr))
        return hr;
    Com<winrt::IAsyncOperation> opening;
    hr = factory->GetFileFromPathAsync(name, opening.Put());
    if (FAILED(hr) || FAILED(hr = Wait(opening.Get())))
        return hr;
    Com<IInspectable> file;
    hr = opening->GetResults(file.Put());
    if (FAILED(hr) || !file)
        return FAILED(hr) ? hr : E_POINTER;
    return file->QueryInterface(abi::IID_StorageFile, result.PutVoid());
}

HRESULT LockScreen(const std::wstring& path) {
    Com<IInspectable> file;
    HRESULT hr = File(path, file);
    if (FAILED(hr))
        return hr;
    auto factory = winrt::Statics<abi::ILockStatics>(L"Windows.System.UserProfile.LockScreen", abi::IID_LockStatics);
    if (!factory)
        return E_NOINTERFACE;
    Com<abi::IAsyncAction> change;
    hr = factory->SetImageFileAsync(file.Get(), change.Put());
    if (FAILED(hr) || FAILED(hr = Wait(change.Get())))
        return hr;
    return change->GetResults();
}
}

std::wstring Apply(const std::wstring& desktop, const std::wstring& lockScreen) {
    if (desktop.empty() && lockScreen.empty())
        return L"저장한 프리셋이 없습니다";
    std::wstring errors;
    if (!desktop.empty()) {
        if (GetFileAttributesW(desktop.c_str()) == INVALID_FILE_ATTRIBUTES)
            errors += L"배경화면 파일을 찾을 수 없습니다. ";
        else if (!SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, const_cast<wchar_t*>(desktop.c_str()), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE))
            errors += L"배경화면을 바꾸지 못했습니다. ";
    }
    if (!lockScreen.empty()) {
        HRESULT initialized = RoInitialize(RO_INIT_MULTITHREADED);
        HRESULT hr = FAILED(initialized) ? initialized : LockScreen(lockScreen);
        if (SUCCEEDED(initialized))
            RoUninitialize();
        if (FAILED(hr)) {
            Log("wallpaper", "lock screen failed, HRESULT " + std::to_string(long(hr)));
            errors += L"잠금화면을 바꾸지 못했습니다. 파일과 Windows 개인 설정을 확인해 주세요.";
        }
    }
    return errors.empty() ? L"프리셋을 적용했습니다" : errors;
}

bool CheckApis() {
    HRESULT initialized = RoInitialize(RO_INIT_MULTITHREADED);
    HRESULT fileResult = initialized;
    bool factory = false, file = false, missing = false;
    if (SUCCEEDED(initialized)) {
        {
            factory = bool(winrt::Statics<abi::ILockStatics>(L"Windows.System.UserProfile.LockScreen", abi::IID_LockStatics));
            // Resolve an ordinary fixture with a Unicode path; leave the owner's wallpaper alone.
            std::wstring fixture = DataFolder() + L"\\wallpaper-api-시험.txt";
            std::ofstream(std::filesystem::path(fixture), std::ios::binary) << "One TaskBar API fixture";
            Com<IInspectable> resolved;
            fileResult = File(fixture, resolved);
            file = SUCCEEDED(fileResult) && resolved;
            Com<IInspectable> absent;
            missing = FAILED(File(fixture + L".not-present", absent)) && !absent;
            resolved.Reset();
            DeleteFileW(fixture.c_str());
        }
        RoUninitialize();
    }
    Json report = Json::Object();
    report.Set("lockScreenFactory", Json::Of(factory));
    report.Set("storageFileResolution", Json::Of(file));
    report.Set("fileHresult", Json::Of(double(long(fileResult))));
    report.Set("missingFileRejected", Json::Of(missing));
    report.Set("imageChanged", Json::Of(false));
    report.Set("passed", Json::Of(factory && file && missing));
    std::ofstream(std::filesystem::path(DataFolder()) / L"wallpaper-api.json", std::ios::binary) << report.Serialize();
    return factory && file && missing;
}
}
