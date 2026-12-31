#include "shell/PackageIdentity.h"

#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <exdisp.h>
#include <shldisp.h>
#include <servprov.h>
#include <shlguid.h>

#include <string>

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

namespace {
// the identity package is registered for this user (else a shell start would only show an error).
bool Registered() {
    UINT32 count = 0, length = 0;
    LONG result = GetPackagesByPackageFamily(L"OneTaskBar.Desktop_t4xw24pnxmkbp", &count, nullptr, &length, nullptr);
    return (result == ERROR_SUCCESS || result == ERROR_INSUFFICIENT_BUFFER) && count > 0;
}

std::wstring HandoverFile() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return L"";
    std::wstring path = std::wstring(local) + L"\\OneTaskBar\\Native\\handover-arguments.txt";
    CoTaskMemFree(local);
    return path;
}

ULONGLONG NowTicks() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
}

static bool PassArgumentsToExplorer(const std::wstring& arguments, std::wstring& file, ULONGLONG& now) {
    // The words, after the time they were left (a stale file is ignored).
    if (HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); handle != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(handle, &now, sizeof(now), &written, nullptr);
        WriteFile(handle, arguments.c_str(), DWORD(arguments.size() * sizeof(wchar_t)), &written, nullptr);
        CloseHandle(handle);
    }
    wchar_t windows[MAX_PATH] = L"";
    GetWindowsDirectoryW(windows, MAX_PATH);
    std::wstring explorer = std::wstring(windows) + L"\\explorer.exe";
    std::wstring command = L"\"" + explorer + L"\" \"shell:AppsFolder\\" + std::wstring(kAppId) + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    bool started = CreateProcessW(explorer.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process) != FALSE;
    if (started) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        DeleteFileW(file.c_str());
    }
    Log("identity", started ? "elevated: handed to the shell for a start with the identity" : "elevated: shell hand-over failed");
    return started;
}

// an elevated start hands itself to the running shell the way the C# build did — explorer.exe
// "shell:AppsFolder\<package app>" — which starts the package entry with the identity (Windows notifications) also on an
// account that is always elevated (the built-in Administrator). The shell start carries no words, so they are left in
// a file the new start picks up (identity::HandedArguments). The activation manager used for normal starts refuses
// elevated callers.
bool HandToShell(const std::wstring& arguments) {
    if (!Registered()) {
        Log("identity", "elevated, and the identity package is not registered");
        return false;
    }
    // A shell must be running already, or the explorer started here would become a shell itself.
    for (int wait = 0; !GetShellWindow() && wait < 60; ++wait) Sleep(500);
    if (!GetShellWindow()) {
        Log("identity", "elevated, and no shell to hand over to");
        return false;
    }
    std::wstring file = HandoverFile();
    if (file.empty()) return false;
    // Once per 30 s at most, so a start the shell gives back without the identity cannot loop.
    ULONGLONG now = NowTicks(), last = 0;
    std::wstring stamp = file + L".stamp";
    if (HANDLE handle = CreateFileW(stamp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); handle != INVALID_HANDLE_VALUE) {
        DWORD read = 0;
        ReadFile(handle, &last, sizeof(last), &read, nullptr);
        CloseHandle(handle);
    }
    if (last && now > last && now - last < 30ULL * 10000000ULL) {
        Log("identity", "started again without the identity right after a hand-over: staying as is");
        return false;
    }
    if (HANDLE handle = CreateFileW(stamp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); handle != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(handle, &now, sizeof(now), &written, nullptr);
        CloseHandle(handle);
    }
    return PassArgumentsToExplorer(arguments, file, now);
}
}  // namespace

bool identity::Relaunch(const std::wstring& arguments) {
    if (Current() || arguments.find(L"--unpackaged") != std::wstring::npos) return false;
    // Only the copy the package points at: <LocalAppData>\OneTaskBar\App\Native\OneTaskBarNative.exe.
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return false;
    std::wstring expected = std::wstring(local) + L"\\OneTaskBar\\App\\Native\\OneTaskBarNative.exe";
    CoTaskMemFree(local);
    if (_wcsicmp(self, expected.c_str()) != 0) return false;
    if (Elevated()) return HandToShell(arguments);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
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
    if (SUCCEEDED(com)) CoUninitialize();
    // Issue 35: on some PCs the activation manager refuses the package start although the registration is fine; the
    // shell's own start (as for elevated starts) is tried then, before staying without the identity.
    if (!started) started = HandToShell(arguments);
    if (!started && arguments.find(L"--notify-access") != std::wstring::npos) {
        MessageBoxW(nullptr,
                    L"Windows 알림 연결은 등록되었지만 Windows가 One TaskBar를 알림을 읽을 수 있는 상태로 시작하지 않았습니다.\n\n"
                    L"PC를 다시 시작한 뒤 One TaskBar를 실행해 보세요. 그래도 같다면 %LOCALAPPDATA%\\OneTaskBar\\Native\\native.log 파일을 첨부해 알려 주세요.",
                    L"One TaskBar", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
    }
    return started;
}

std::wstring identity::HandedArguments() {
    std::wstring file = HandoverFile();
    if (file.empty()) return L"";
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return L"";
    ULONGLONG left = 0;
    DWORD read = 0;
    std::wstring words;
    if (ReadFile(handle, &left, sizeof(left), &read, nullptr) && read == sizeof(left)) {
        wchar_t buffer[1024];
        while (ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) && read) words.append(buffer, read / sizeof(wchar_t));
    }
    CloseHandle(handle);
    DeleteFileW(file.c_str());
    ULONGLONG now = NowTicks();
    if (!left || now < left || now - left > 60ULL * 10000000ULL) return L"";
    Log("identity", "started by the shell hand-over");
    return words;
}

}  // namespace otb
