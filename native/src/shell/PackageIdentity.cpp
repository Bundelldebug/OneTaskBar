#include "shell/PackageIdentity.h"

#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

namespace {
// The family name follows from the package name and publisher, so it is the same on every PC.
const wchar_t* kAppId = L"OneTaskBar.Desktop_t4xw24pnxmkbp!Native";

bool Elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}
}  // namespace

bool identity::Current() {
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

bool identity::Relaunch(const std::wstring& arguments) {
    if (Current() || Elevated() || arguments.find(L"--unpackaged") != std::wstring::npos) return false;
    // Only the copy the package points at: <LocalAppData>\OneTaskBar\App\Native\OneTaskBarNative.exe.
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return false;
    std::wstring expected = std::wstring(local) + L"\\OneTaskBar\\App\\Native\\OneTaskBarNative.exe";
    CoTaskMemFree(local);
    if (_wcsicmp(self, expected.c_str()) != 0) return false;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool started = false;
    {
        Com<IApplicationActivationManager> manager;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_IApplicationActivationManager, manager.PutVoid()))) {
            DWORD process = 0;
            HRESULT result = manager->ActivateApplication(kAppId, arguments.c_str(), AO_NOERRORUI, &process);
            started = SUCCEEDED(result);
            Log("identity", started ? "relaunched with the package identity" : "package start refused " + std::to_string(result));
        }
    }
    CoUninitialize();
    return started;
}

}  // namespace otb
