#include "launcher/AppMenu.h"
#include "launcher/AppUninstall.h"
#include "ui/TouchInput.h"
#include "shell/AdminSupport.h"

#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <fstream>
#include <string>
#include <thread>

#include "core/Com.h"
#include "core/Log.h"
#include "shell/AppWindows.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "shell/WebAppId.h"

namespace otb {

std::function<void()> dockPinsChanged;

namespace {

bool Same(const std::wstring& a, const std::wstring& b) { return !a.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0; }

std::wstring TrimPath(std::wstring s) {
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'"')) s.erase(s.begin());
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'"')) s.pop_back();
    if (s.find(L'%') != std::wstring::npos) {
        wchar_t expanded[MAX_PATH * 4]{};
        DWORD n = ExpandEnvironmentStringsW(s.c_str(), expanded, ARRAYSIZE(expanded));
        if (n > 0 && n < ARRAYSIZE(expanded)) s = expanded;
    }
    return s;
}

bool FileExistsRaw(const std::wstring& path) {
    if (path.empty() || path.find(L'!') != std::wstring::npos) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ResolveExistingFile(const std::wstring& raw) {
    std::wstring path = TrimPath(raw);
    if (path.empty() || path.find(L'!') != std::wstring::npos) return {};
    if (FileExistsRaw(path)) return path;
    // Handle command lines like `C:\App\tool.exe --flag` by trimming at executable extension boundaries.
    for (const wchar_t* ext : {L".exe", L".lnk", L".cmd", L".bat", L".msc", L".com"}) {
        std::wstring lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        size_t pos = lower.find(ext);
        if (pos != std::wstring::npos) {
            std::wstring candidate = TrimPath(path.substr(0, pos + wcslen(ext)));
            if (FileExistsRaw(candidate)) return candidate;
        }
    }
    // Bare executable name on PATH (e.g., wt.exe, cmd.exe, powershell.exe).
    if (path.find(L'\\') == std::wstring::npos && path.find(L'/') == std::wstring::npos) {
        wchar_t found[MAX_PATH * 4]{};
        DWORD n = SearchPathW(nullptr, path.c_str(), L".exe", ARRAYSIZE(found), found, nullptr);
        if (n > 0 && n < ARRAYSIZE(found) && FileExistsRaw(found)) return found;
    }
    return {};
}

bool EndsWithNoCase(const std::wstring& text, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return text.size() >= n && _wcsicmp(text.c_str() + text.size() - n, suffix) == 0;
}

struct LaunchSpec {
    std::wstring file;
    std::wstring args;
    std::wstring dir;
};

bool ResolveShortcut(const std::wstring& lnkPath, LaunchSpec& out) {
    Com<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), link.PutVoid())) || !link) return false;
    Com<IPersistFile> persist;
    if (FAILED(link->QueryInterface(__uuidof(IPersistFile), persist.PutVoid())) || !persist) return false;
    if (FAILED(persist->Load(lnkPath.c_str(), STGM_READ))) return false;
    wchar_t target[MAX_PATH * 4]{};
    wchar_t args[2048]{};
    wchar_t dir[MAX_PATH * 4]{};
    if (FAILED(link->GetPath(target, ARRAYSIZE(target), nullptr, SLGP_RAWPATH)) || !target[0]) {
        if (FAILED(link->GetPath(target, ARRAYSIZE(target), nullptr, 0)) || !target[0]) return false;
    }
    std::wstring resolved = ResolveExistingFile(target);
    if (resolved.empty()) return false;
    link->GetArguments(args, ARRAYSIZE(args));
    link->GetWorkingDirectory(dir, ARRAYSIZE(dir));
    out.file = resolved;
    out.args = args;
    out.dir = TrimPath(dir);
    return true;
}

std::wstring ResolveKnownFolderId(const std::wstring& id) {
    if (id.size() < 40 || id[0] != L'{') return {};
    size_t close = id.find(L'}');
    if (close == std::wstring::npos || close + 1 >= id.size() || id[close + 1] != L'\\') return {};
    GUID folderId{};
    if (FAILED(CLSIDFromString(id.substr(0, close + 1).c_str(), &folderId))) return {};
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, 0, nullptr, &base)) || !base) return {};
    std::wstring resolved = std::wstring(base) + id.substr(close + 1);
    CoTaskMemFree(base);
    return ResolveExistingFile(resolved);
}

std::wstring ResolveAppsFolderTarget(const std::wstring& appId) {
    if (appId.empty()) return {};
    Com<IShellItem2> item;
    const std::wstring parsing = L"shell:AppsFolder\\" + appId;
    if (FAILED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, __uuidof(IShellItem2), item.PutVoid())) || !item) return {};
    PWSTR target = nullptr;
    std::wstring resolved;
    if (SUCCEEDED(item->GetString(PKEY_Link_TargetParsingPath, &target)) && target) {
        resolved = ResolveExistingFile(target);
        CoTaskMemFree(target);
    }
    return resolved;
}

std::wstring ExtractXmlAttr(const std::string& tag, const char* attr) {
    std::string needle = std::string(attr) + "=\"";
    size_t at = tag.find(needle);
    if (at == std::string::npos) return {};
    at += needle.size();
    size_t end = tag.find('"', at);
    if (end == std::string::npos) return {};
    return Widen(tag.substr(at, end - at));
}

std::wstring LocalWindowsAppsDir() {
    PWSTR localApp = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) || !localApp) return {};
    std::wstring dir = std::wstring(localApp) + L"\\Microsoft\\WindowsApps\\";
    CoTaskMemFree(localApp);
    return dir;
}

// The install folder of the family's first package; empty when it cannot be found.
std::wstring PackageFolder(const std::wstring& family) {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return {};
    using GetPkgsFn = LONG(WINAPI*)(PCWSTR, UINT32*, PWSTR*, UINT32*, WCHAR*);
    using GetPathFn = LONG(WINAPI*)(PCWSTR, UINT32*, PWSTR);
    auto getPkgs = reinterpret_cast<GetPkgsFn>(reinterpret_cast<void*>(GetProcAddress(k32, "GetPackagesByPackageFamily")));
    auto getPath = reinterpret_cast<GetPathFn>(reinterpret_cast<void*>(GetProcAddress(k32, "GetPackagePathByFullName")));
    if (!getPkgs || !getPath) return {};

    UINT32 count = 0, bufLen = 0;
    LONG rc = getPkgs(family.c_str(), &count, nullptr, &bufLen, nullptr);
    if (rc != ERROR_INSUFFICIENT_BUFFER || count == 0 || bufLen == 0) return {};
    std::vector<PWSTR> names(count);
    std::vector<wchar_t> buffer(bufLen);
    if (getPkgs(family.c_str(), &count, names.data(), &bufLen, buffer.data()) != ERROR_SUCCESS || count == 0) return {};

    UINT32 pathLen = 0;
    if (getPath(names[0], &pathLen, nullptr) != ERROR_INSUFFICIENT_BUFFER || pathLen == 0) return {};
    std::wstring pkgDir(pathLen, L'\0');
    if (getPath(names[0], &pathLen, pkgDir.data()) != ERROR_SUCCESS) return {};
    while (!pkgDir.empty() && pkgDir.back() == L'\0') pkgDir.pop_back();
    if (pkgDir.empty()) return {};
    return pkgDir;
}

// The program an <Application> starts: its AppExecutionAlias inside %LOCALAPPDATA%\Microsoft\WindowsApps when declared,
// because WindowsApps package folders often deny direct non-alias elevation, else its Executable. Only files that exist.
std::wstring ManifestProgram(const std::string& openTag, const std::string& block, const std::wstring& windowsApps, const std::wstring& pkgDir) {
    size_t aliasPos = 0;
    while (!windowsApps.empty() && (aliasPos = block.find("ExecutionAlias", aliasPos)) != std::string::npos) {
        size_t aliasEnd = block.find('>', aliasPos);
        if (aliasEnd == std::string::npos) break;
        std::wstring alias = ExtractXmlAttr(block.substr(aliasPos, aliasEnd - aliasPos + 1), "Alias");
        aliasPos = aliasEnd + 1;
        if (alias.empty()) continue;
        std::wstring candidate = ResolveExistingFile(windowsApps + alias);
        if (!candidate.empty()) return candidate;
    }
    std::wstring executable = ExtractXmlAttr(openTag, "Executable");
    return executable.empty() ? std::wstring() : ResolveExistingFile(pkgDir + L"\\" + executable);
}

std::string ManifestText(const std::wstring& pkgDir) {
    std::ifstream in((pkgDir + L"\\AppxManifest.xml").c_str(), std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::wstring ResolvePackagedAppExecutable(const std::wstring& appId) {
    size_t bang = appId.find(L'!');
    if (bang == std::wstring::npos || bang == 0 || bang + 1 >= appId.size()) return {};
    std::wstring family = appId.substr(0, bang);
    std::wstring entryId = appId.substr(bang + 1);

    const std::wstring pkgDir = PackageFolder(family);
    if (pkgDir.empty()) return {};

    const std::string xml = ManifestText(pkgDir);
    if (xml.empty()) return {};

    std::wstring windowsApps = LocalWindowsAppsDir();
    std::wstring fallbackExe;
    size_t pos = 0;
    while ((pos = xml.find("<Application ", pos)) != std::string::npos) {
        size_t close = xml.find("</Application>", pos);
        size_t tagEnd = xml.find('>', pos);
        if (tagEnd == std::string::npos) break;
        std::string openTag = xml.substr(pos, tagEnd - pos + 1);
        std::string block = close != std::string::npos ? xml.substr(pos, close - pos) : openTag;
        pos = (close != std::string::npos) ? close + 14 : tagEnd + 1;

        std::wstring id = ExtractXmlAttr(openTag, "Id");
        bool idMatches = Same(id, entryId);
        std::wstring entryPoint = ExtractXmlAttr(openTag, "EntryPoint");
        std::wstring trustLevel = ExtractXmlAttr(openTag, "uap10:TrustLevel");
        // Pure UWP AppContainer apps (non-FullTrust EntryPoint without mediumIL) cannot be elevated via ShellExecute "runas".
        bool fullTrust = entryPoint.empty() || Same(entryPoint, L"Windows.FullTrustApplication") || Same(trustLevel, L"mediumIL");
        if (!fullTrust) {
            if (idMatches) return {};
            continue;
        }

        const std::wstring candidate = ManifestProgram(openTag, block, windowsApps, pkgDir);
        if (candidate.empty()) continue;
        if (idMatches) return candidate;
        if (fallbackExe.empty()) fallbackExe = candidate;
    }
    return fallbackExe;
}

std::wstring ResolveWindowExecutable(HWND window) {
    if (!window || !IsWindow(window)) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid) return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    wchar_t path[MAX_PATH * 4]{};
    DWORD len = ARRAYSIZE(path);
    std::wstring result;
    if (QueryFullProcessImageNameW(proc, 0, path, &len) && len > 0) result = ResolveExistingFile(path);
    CloseHandle(proc);
    return result;
}

std::wstring ParentDir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

bool ShellRunAs(const LaunchSpec& spec) {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = spec.file.c_str();
    sei.lpParameters = spec.args.empty() ? nullptr : spec.args.c_str();
    std::wstring dir = !spec.dir.empty() ? spec.dir : ParentDir(spec.file);
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

}  // namespace

std::wstring ResolveElevationTarget(const std::wstring& appId, const std::wstring& target, const std::wstring& executable, HWND window) {
    if (auto p = ResolveExistingFile(target); !p.empty()) return p;
    if (auto p = ResolveExistingFile(executable); !p.empty()) return p;
    if (auto p = ResolveExistingFile(appId); !p.empty()) return p;
    if (auto known = ResolveKnownFolderId(appId); !known.empty()) return known;
    if (auto linked = ResolveAppsFolderTarget(appId); !linked.empty()) return linked;
    if (auto packaged = ResolvePackagedAppExecutable(appId); !packaged.empty()) return packaged;
    if (auto running = ResolveWindowExecutable(window); !running.empty()) return running;
    return {};
}

bool LaunchElevated(const std::wstring& appId, const std::wstring& target, const std::wstring& executable, HWND window) {
    std::wstring resolved = ResolveElevationTarget(appId, target, executable, window);
    if (resolved.empty()) return false;
    std::thread([resolved] {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        LaunchSpec spec{resolved, {}, {}};
        bool resolvedLink = false;
        if (EndsWithNoCase(resolved, L".lnk")) {
            LaunchSpec expanded;
            if (ResolveShortcut(resolved, expanded)) {
                spec = expanded;
                resolvedLink = true;
            }
        }
        bool ok = ShellRunAs(spec);
        if (!ok && resolvedLink) {
            DWORD err = GetLastError();
            if (err != ERROR_CANCELLED) ok = ShellRunAs({resolved, {}, {}});
        }
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_CANCELLED) {
                Log("elevate", "runas failed (" + std::to_string(err) + ") for " + Narrow(spec.file));
            }
        }
        if (SUCCEEDED(hr)) CoUninitialize();
    }).detach();
    return true;
}

static int ExecuteAppMenuChoice(auto& tile, bool*& changed, auto& ref, bool& onStart, bool& onDock, auto& windows,
    std::wstring& program, const std::wstring& elevated, bool& elevatable, int& choice) {
    switch (choice) {
    case 1:
        LaunchApp(AppsFolderId(tile.appId) ? tile.appId : L"", program);
        return 0;
    case 2:
        if (elevatable) {
            HWND firstWindow = windows.empty() ? nullptr : windows.front();
            LaunchElevated(tile.appId, tile.target, tile.executable, firstWindow);
        }
        return 0;
    case 3:
        if (data::SetStartPinned(ref, !onStart) && changed) *changed = true;
        return 0;
    case 4:
        if (data::SetDockPinned(ref, !onDock)) {
            if (changed) *changed = true;
            if (dockPinsChanged) dockPinsChanged();
        }
        return 0;
    case 5:
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
    case 6:
        for (HWND window : windows)
            if (IsWindow(window)) admin::Close(window);
        return 0;
    case 7:
        UninstallApp(tile.name, tile.appId, tile.target, tile.executable);
        return 0;
    default:
        return choice >= 100 ? choice : 0;
    }
}

static bool OnDock(const StartTile& tile) {
    const bool tileWeb = webapp::IsWebApp(tile.appId, tile.target, tile.executable);
    for (const auto& pin : LoadDockPins()) {
        const bool pinWeb = webapp::IsWebApp(pin.appId, pin.target, pin.executable);
        if (tileWeb || pinWeb) {
            if (Same(pin.key, tile.key) ||
                webapp::SameWebApp(pin.appId, pin.target, pin.executable, tile.appId, tile.target, tile.executable)) {
                return true;
            }
            continue;
        }
        if (Same(pin.key, tile.key) || Same(pin.Identity(), tile.Identity())) return true;
    }
    return false;
}

static std::vector<HWND> WindowsOf(const StartTile& tile) {
    std::vector<HWND> windows;
    const bool tileWeb = webapp::IsWebApp(tile.appId, tile.target, tile.executable);
    for (const auto& window : ListAppWindows()) {
        const bool winWeb = webapp::IsWebApp(window.appId, L"", window.executable);
        if (tileWeb || winWeb) {
            if (Same(window.appId, tile.appId) ||
                webapp::SameWebApp(window.appId, L"", window.executable, tile.appId, tile.target, tile.executable)) {
                windows.push_back(window.handle);
            }
            continue;
        }
        if (Same(window.appId, tile.appId) || Same(window.executable, tile.executable)) windows.push_back(window.handle);
    }
    return windows;
}

int RunAppMenu(const StartTile& tile, const std::vector<GlassMenuItem>& extra, bool* changed) {
    data::AppRef ref{tile.key, tile.name, tile.appId, tile.target, tile.executable};
    bool writable = data::Writable(), onStart = data::StartPinned(ref), onDock = OnDock(tile);
    std::vector<HWND> windows = WindowsOf(tile);
    std::wstring program = !tile.target.empty() ? tile.target : tile.executable;
    HWND firstWindow = windows.empty() ? nullptr : windows.front();
    std::wstring elevated = ResolveElevationTarget(tile.appId, tile.target, tile.executable, firstWindow);
    bool elevatable = !elevated.empty();
    std::vector<GlassMenuItem> entries = {{1, L"새로 열기", "window"},
                                          {2, L"관리자 권한으로 실행", "shield", elevatable},
                                          {3, onStart ? L"시작 화면에서 고정 해제" : L"시작 화면에 고정", "pin", writable},
                                          {4, onDock ? L"독에서 고정 해제" : L"독에 고정", "pin", writable},
                                          {5, L"작업 관리자 열기", "window"}};
    if (!windows.empty()) entries.push_back({6, L"창 닫기", "close"});
    entries.push_back({7, L"앱 삭제", "close", CanUninstall(tile.appId, tile.target, tile.executable)});
    if (!extra.empty()) {
        entries.push_back({});
        entries.insert(entries.end(), extra.begin(), extra.end());
    }
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run(entries, at);
    return ExecuteAppMenuChoice(tile, changed, ref, onStart, onDock, windows, program, elevated, elevatable, choice);
}

}  // namespace otb
