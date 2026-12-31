#include "shell/Maintenance.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <string>
#include <thread>

#include "core/Background.h"
#include "core/Log.h"
#include "shell/LogonTask.h"
#include "system/SoftwareUpdate.h"

namespace otb::maintenance {

namespace {

std::wstring Folder() {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring folder = path;
    return folder.substr(0, folder.find_last_of(L'\\'));
}

// <LocalAppData>\OneTaskBar\App
std::wstring InstalledApp() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return L"";
    std::wstring app = std::wstring(local) + L"\\OneTaskBar\\App";
    CoTaskMemFree(local);
    return app;
}

bool File(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool Installed() {
    std::wstring app = InstalledApp();
    return !app.empty() && _wcsicmp(Folder().c_str(), (app + L"\\Native").c_str()) == 0;
}

std::wstring PowerShell() {
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    return std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
}

std::wstring ScriptLine(const wchar_t* script) {
    return L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + Folder() + L"\\" + script + L"\"";
}

// Runs PowerShell hidden, elevated when asked, and returns its exit code: 0 done, 2 declined by the user.
outside::Result Script(const std::wstring& parameters, bool elevated) {
    std::wstring program = PowerShell();
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = elevated ? L"runas" : L"open";
    info.lpFile = program.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        DWORD error = GetLastError();
        Log("maintenance", "script not started " + std::to_string(error));
        return error == ERROR_CANCELLED ? outside::Result::kCancelled : outside::Result::kFailed;
    }
    DWORD code = 1;
    if (WaitForSingleObject(info.hProcess, 150000) == WAIT_OBJECT_0) GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    Log("maintenance", "script exit " + std::to_string(code));
    return code == 0 ? outside::Result::kDone : code == 2 ? outside::Result::kCancelled : outside::Result::kFailed;
}

}  // namespace

bool CanLinkNotifications() { return Installed() && File(Folder() + L"\\Register-Identity.ps1"); }

bool WindowsLinksNotifications() {
    std::ifstream file(std::filesystem::path(Folder() + L"\\Package.appxmanifest"));
    const std::string manifest{std::istreambuf_iterator<char>(file), {}}, name = "MinVersion=\"";
    const size_t at = manifest.find(name);
    unsigned major = 0, minor = 0, build = 0;
    if (at == std::string::npos || sscanf(manifest.c_str() + at + name.size(), "%u.%u.%u", &major, &minor, &build) != 3) return true;
    OSVERSIONINFOW system{};
    system.dwOSVersionInfoSize = sizeof(system);
    auto version = reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    return !version || version(&system) != 0 || system.dwBuildNumber >= build;
}

bool ClassicPresent() {
    if (!Installed() || !File(Folder() + L"\\Remove-Classic.ps1")) return false;
    std::wstring app = InstalledApp();
    return File(app + L"\\OneTaskBar.exe") || File(app + L"\\Uninstall.ps1");
}

bool CanInstallUpdate() { return Installed(); }

outside::Result RunInstallUpdate(const std::wstring& commandLine) {
    std::wstring word = outside::Word(commandLine, L"--install-update"), file = update::SetupFile();
    std::string expected;
    for (wchar_t c : word) expected += char(c & 0x7f);
    if (!Installed() || file.empty() || expected.size() != 64 || update::Hash(file) != expected) {
        Log("maintenance", "update not started: the setup program is not the verified one");
        return outside::Result::kFailed;
    }
    // The user's own shortcuts stay as they are.
    std::wstring line = L"\"" + file + L"\" --quiet --no-shortcut";
    std::wstring folder = file.substr(0, file.find_last_of(L'\\'));
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(file.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_BREAKAWAY_FROM_JOB, nullptr, folder.c_str(), &startup, &process) &&
        !CreateProcessW(file.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &startup, &process)) {
        Log("maintenance", "update not started " + std::to_string(GetLastError()));
        return outside::Result::kFailed;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Log("maintenance", "update setup started");
    return outside::Result::kDone;
}

bool BeginLinkNotifications(HWND target, UINT message) {
    static std::atomic<bool> running{false};
    if (running.exchange(true)) return false;
    background::Run("Maintenance.BeginLinkNotifications", [target, message] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        outside::Result result = outside::Run(L"--link-notifications", 180);
        if (SUCCEEDED(com)) CoUninitialize();
        running = false;
        PostMessageW(target, message, WPARAM(result), 0);
    });
    return true;
}

outside::Result RunLinkNotifications() {
    if (!CanLinkNotifications()) return outside::Result::kFailed;
    return Script(ScriptLine(L"Register-Identity.ps1") + L" -Now -OwnerSid \"" + logon::CurrentSid() + L"\"", true);
}

outside::Result RunRemoveClassic() {
    if (!ClassicPresent()) return outside::Result::kFailed;
    return Script(ScriptLine(L"Remove-Classic.ps1"), false);
}

}  // namespace otb::maintenance
