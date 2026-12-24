#include "launcher/AppUninstall.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <thread>

#include "core/Background.h"
#include "core/Log.h"
#include "ui/Loc.h"

namespace otb {

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }

bool Packaged(const std::wstring& appId) {
    return appId.find(L'!') != std::wstring::npos && appId.find(L'\\') == std::wstring::npos && appId.find(L'/') == std::wstring::npos;
}

// Package family names hold only letters, digits, dots, dashes and underscores: nothing else reaches the command line.
std::wstring FamilyName(const std::wstring& appId) {
    std::wstring family = appId.substr(0, appId.find(L'!'));
    for (wchar_t c : family)
        if (!iswalnum(c) && c != L'.' && c != L'_' && c != L'-') return {};
    return family;
}

std::wstring Folder(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

bool StartsWith(const std::wstring& text, const std::wstring& prefix) {
    return !prefix.empty() && text.size() >= prefix.size() && _wcsnicmp(text.c_str(), prefix.c_str(), prefix.size()) == 0 &&
           (text.size() == prefix.size() || text[prefix.size()] == L'\\' || text[prefix.size()] == L'/');
}

std::wstring ReadString(HKEY key, const wchar_t* name) {
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < 2) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, nullptr, reinterpret_cast<BYTE*>(value.data()), &size) != ERROR_SUCCESS) return {};
    while (!value.empty() && value.back() == L'\0') value.pop_back();
    if (type == REG_EXPAND_SZ) {
        wchar_t expanded[2048];
        DWORD length = ExpandEnvironmentStringsW(value.c_str(), expanded, ARRAYSIZE(expanded));
        if (length > 0 && length <= ARRAYSIZE(expanded)) value = expanded;
    }
    return value;
}

DWORD ReadNumber(HKEY key, const wchar_t* name) {
    DWORD value = 0, size = sizeof(value);
    RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value;
}

namespace {
struct UninstallRegistryRoot {
    HKEY hive;
    const wchar_t* path;
    REGSAM view;
};
}

static std::wstring FindUninstallEntry(const std::wstring& name, const std::wstring& executable) {
    static const UninstallRegistryRoot roots[] = {{HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", KEY_WOW64_64KEY},
                                 {HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", KEY_WOW64_32KEY},
                                 {HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0}};
    const std::wstring folder = Folder(executable);
    std::wstring byName, byFolder;
    size_t deepest = 0;
    for (const auto& root : roots) {
        HKEY list = nullptr;
        if (RegOpenKeyExW(root.hive, root.path, 0, KEY_READ | root.view, &list) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD index = 0;; ++index) {
            DWORD length = ARRAYSIZE(sub);
            if (RegEnumKeyExW(list, index, sub, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            HKEY entry = nullptr;
            if (RegOpenKeyExW(list, sub, 0, KEY_READ | root.view, &entry) != ERROR_SUCCESS) continue;
            if (!ReadNumber(entry, L"SystemComponent")) {
                std::wstring command = ReadString(entry, L"UninstallString");
                if (!command.empty()) {
                    // Windows Installer entries: "/I{id}" would open the repair page, "/X{id}" removes.
                    size_t installer = command.find(L"/I{");
                    if (installer != std::wstring::npos && _wcsnicmp(command.c_str(), L"MsiExec", 7) == 0) command[installer + 1] = L'X';
                    if (byName.empty() && Same(ReadString(entry, L"DisplayName"), name)) byName = command;
                    std::wstring location = ReadString(entry, L"InstallLocation");
                    while (!location.empty() && (location.back() == L'\\' || location.back() == L'/')) location.pop_back();
                    if (location.size() > 3 && StartsWith(folder, location) && location.size() > deepest) {
                        deepest = location.size();
                        byFolder = command;
                    }
                }
            }
            RegCloseKey(entry);
        }
        RegCloseKey(list);
    }
    return !byName.empty() ? byName : byFolder;
}

// The uninstall command of the desktop program in Windows' uninstall list: the entry with the app's name, else the one
// whose install folder holds the program (the deepest).
std::wstring FindUninstallCommand(const std::wstring& name, const std::wstring& executable) {
    return FindUninstallEntry(name, executable);
}

// The program and its arguments from a command line, as ShellExecute takes them (it asks for elevation if the program wants it).
void SplitCommand(const std::wstring& command, std::wstring& program, std::wstring& arguments) {
    std::wstring text = command;
    size_t start = text.find_first_not_of(L" \t");
    text = start == std::wstring::npos ? L"" : text.substr(start);
    if (!text.empty() && text[0] == L'"') {
        size_t close = text.find(L'"', 1);
        program = text.substr(1, close == std::wstring::npos ? std::wstring::npos : close - 1);
        arguments = close == std::wstring::npos ? L"" : text.substr(close + 1);
    } else {
        size_t exe = text.find(L".exe");
        size_t end = exe == std::wstring::npos ? text.find(L' ') : exe + 4;
        program = text.substr(0, end);
        arguments = end == std::wstring::npos ? L"" : text.substr(end);
    }
    size_t first = arguments.find_first_not_of(L" \t");
    arguments = first == std::wstring::npos ? L"" : arguments.substr(first);
}

bool RemovePackage(const std::wstring& family) {
    std::wstring line = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -Command "
                        L"\"Get-AppxPackage | Where-Object { $_.PackageFamilyName -eq '" + family + L"' } | Remove-AppxPackage -ErrorAction Stop\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return false;
    DWORD code = 1;
    // A removal takes seconds; one that has not ended after two minutes is left running.
    if (WaitForSingleObject(process.hProcess, 120000) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
    else code = 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}

void OpenInstalledApps() { ShellExecuteW(nullptr, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL); }

}  // namespace

bool CanUninstall(const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
    return !appId.empty() || !target.empty() || !executable.empty();
}

void UninstallApp(const std::wstring& name, const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
    background::Run("AppUninstall.UninstallApp", [name, appId, target, executable] {
        std::wstring shown = name.empty() ? loc::Say(L"이 앱", L"this app", L"このアプリ", L"此应用") : name;
        std::wstring question = loc::Say(L"‘%s’ 앱을 삭제할까요?", L"Uninstall \"%s\"?", L"「%s」をアンインストールしますか?", L"要卸载“%s”吗?");
        size_t at = question.find(L"%s");
        if (at != std::wstring::npos) question.replace(at, 2, shown);
        const std::wstring title = L"One TaskBar";
        if (MessageBoxW(nullptr, question.c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND) != IDYES) return;
        if (Packaged(appId)) {
            std::wstring family = FamilyName(appId);
            if (!family.empty() && RemovePackage(family)) {
                Log("uninstall", "removed package " + Narrow(family));
                if (onUninstallFinished) onUninstallFinished(appId, target, executable);
                return;
            }
            Log("uninstall", "package removal failed; opened Installed apps");
            OpenInstalledApps();
            return;
        }
        std::wstring command = FindUninstallCommand(shown, !executable.empty() ? executable : target);
        if (command.empty()) {
            Log("uninstall", "no uninstall entry for " + Narrow(shown) + "; opened Installed apps");
            OpenInstalledApps();
            return;
        }
        std::wstring program, arguments;
        SplitCommand(command, program, arguments);
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"open";
        sei.lpFile = program.c_str();
        sei.lpParameters = arguments.empty() ? nullptr : arguments.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei)) {
            OpenInstalledApps();
            return;
        }
        Log("uninstall", "started the uninstaller of " + Narrow(shown));
        if (sei.hProcess) {
            for (int step = 0; step < 600; ++step) {
                if (WaitForSingleObject(sei.hProcess, 0) != WAIT_TIMEOUT) break;
                if (!background::Pause(500)) break;
            }
            CloseHandle(sei.hProcess);
        }
        if (onUninstallFinished) onUninstallFinished(appId, target, executable);
    });
}

}  // namespace otb
