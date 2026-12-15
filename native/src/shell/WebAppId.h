#pragma once

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core/Com.h"

namespace otb::webapp {

inline std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

inline std::wstring FileStemLower(const std::wstring& path) {
    if (path.empty()) return {};
    size_t slash = path.find_last_of(L"\\/");
    std::wstring leaf = slash == std::wstring::npos ? path : path.substr(slash + 1);
    size_t dot = leaf.find_last_of(L'.');
    if (dot != std::wstring::npos) leaf.resize(dot);
    return Lower(std::move(leaf));
}

inline bool EndsWithLower(const std::wstring& text, const wchar_t* suffix) {
    std::wstring low = Lower(text);
    std::wstring suf = suffix;
    return low.size() >= suf.size() && low.compare(low.size() - suf.size(), suf.size(), suf) == 0;
}

inline bool IsProxyBrowserExe(const std::wstring& path) {
    std::wstring stem = FileStemLower(path);
    return stem.size() > 6 && stem.compare(stem.size() - 6, 6, L"_proxy") == 0;
}

inline std::wstring BrowserFamily(const std::wstring& appId, const std::wstring& executable) {
    std::wstring id = Lower(appId);
    if (id.rfind(L"chrome", 0) == 0) return L"chrome";
    if (id.rfind(L"msedge", 0) == 0 || id.rfind(L"microsoft.edge", 0) == 0) return L"edge";
    if (id.rfind(L"samsunginternet", 0) == 0 || id.rfind(L"samsung.internet", 0) == 0) return L"samsung";
    if (id.rfind(L"whale", 0) == 0) return L"whale";
    if (id.rfind(L"brave", 0) == 0) return L"brave";
    if (id.rfind(L"vivaldi", 0) == 0) return L"vivaldi";
    if (id.rfind(L"opera", 0) == 0) return L"opera";

    std::wstring stem = FileStemLower(executable);
    if (stem.size() > 6 && stem.compare(stem.size() - 6, 6, L"_proxy") == 0) stem.resize(stem.size() - 6);
    if (stem == L"chrome") return L"chrome";
    if (stem == L"msedge") return L"edge";
    if (stem == L"samsunginternet" || stem == L"internet") return L"samsung";
    if (stem == L"whale") return L"whale";
    if (stem == L"brave") return L"brave";
    if (stem == L"vivaldi") return L"vivaldi";
    if (stem == L"opera") return L"opera";
    return stem;
}

inline std::wstring ExtractCrxToken(const std::wstring& appId) {
    std::wstring low = Lower(appId);
    size_t pos = low.find(L"_crx_");
    if (pos == std::wstring::npos) return {};
    pos += 5;
    size_t end = pos;
    while (end < low.size() && (std::iswalnum(low[end]) || low[end] == L'_' || low[end] == L'-')) ++end;
    if (end <= pos) return {};
    return low.substr(pos, end - pos);
}

inline std::wstring ExtractTokenFromArgs(const std::wstring& args) {
    if (args.empty()) return {};
    std::wstring low = Lower(args);
    auto readValue = [&](const wchar_t* flag, const wchar_t* prefix) -> std::wstring {
        size_t pos = low.find(flag);
        if (pos == std::wstring::npos) return {};
        pos += wcslen(flag);
        while (pos < low.size() && std::iswspace(low[pos])) ++pos;
        if (pos >= low.size()) return {};
        bool quoted = low[pos] == L'"';
        if (quoted) ++pos;
        size_t end = pos;
        while (end < low.size() && (quoted ? low[end] != L'"' : !std::iswspace(low[end]))) ++end;
        if (end <= pos) return {};
        return std::wstring(prefix) + low.substr(pos, end - pos);
    };
    if (auto id = readValue(L"--app-id=", L"crx:"); !id.empty()) return id;
    if (auto url = readValue(L"--app=", L"url:"); !url.empty()) return url;
    return {};
}

inline std::wstring ReadShortcutArgs(const std::wstring& lnkPath) {
    if (!EndsWithLower(lnkPath, L".lnk")) return {};
    Com<IShellLinkW> link;
    Com<IPersistFile> stored;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, link.PutVoid())) ||
        FAILED(link->QueryInterface(IID_IPersistFile, stored.PutVoid())) ||
        FAILED(stored->Load(lnkPath.c_str(), STGM_READ))) {
        return {};
    }
    wchar_t args[2048]{};
    if (FAILED(link->GetArguments(args, ARRAYSIZE(args)))) return {};
    return args;
}

inline std::wstring CachedShortcutToken(const std::wstring& lnkPath) {
    if (!EndsWithLower(lnkPath, L".lnk")) return {};
    static std::mutex gate;
    static std::map<std::wstring, std::wstring> cache;
    std::wstring key = Lower(lnkPath);
    {
        std::lock_guard<std::mutex> lock(gate);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;
    }
    std::wstring token = ExtractTokenFromArgs(ReadShortcutArgs(lnkPath));
    {
        std::lock_guard<std::mutex> lock(gate);
        if (cache.size() > 512) cache.clear();
        cache.emplace(std::move(key), token);
    }
    return token;
}

inline std::wstring SynthesizeAppId(const std::wstring& executable, const std::wstring& args) {
    std::wstring token = ExtractTokenFromArgs(args);
    if (token.rfind(L"crx:", 0) != 0) return {};
    std::wstring crx = token.substr(4);
    std::wstring family = BrowserFamily(L"", executable);
    if (family == L"chrome") return L"Chrome._crx_" + crx;
    if (family == L"edge") return L"MSEdge._crx_" + crx;
    if (family == L"samsung") return L"SamsungInternet._crx_" + crx;
    if (family == L"whale") return L"Whale._crx_" + crx;
    if (family == L"brave") return L"Brave._crx_" + crx;
    return (!family.empty() ? family : L"WebApp") + std::wstring(L"._crx_") + crx;
}

inline std::wstring CanonicalKey(const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
    std::wstring crx = ExtractCrxToken(appId);
    if (!crx.empty()) {
        std::wstring family = BrowserFamily(appId, executable);
        return family.empty() ? (L"crx:" + crx) : (family + L"|crx:" + crx);
    }
    std::wstring shortcutToken = CachedShortcutToken(target);
    if (!shortcutToken.empty()) {
        std::wstring family = BrowserFamily(appId, executable.empty() ? target : executable);
        return family.empty() ? shortcutToken : (family + L"|" + shortcutToken);
    }
    return {};
}

inline bool IsWebApp(const std::wstring& appId, const std::wstring& target, const std::wstring& executable) {
    return !CanonicalKey(appId, target, executable).empty() || IsProxyBrowserExe(executable) || IsProxyBrowserExe(target);
}

inline bool SameWebApp(const std::wstring& appIdA, const std::wstring& targetA, const std::wstring& exeA,
                       const std::wstring& appIdB, const std::wstring& targetB, const std::wstring& exeB) {
    std::wstring keyA = CanonicalKey(appIdA, targetA, exeA);
    std::wstring keyB = CanonicalKey(appIdB, targetB, exeB);
    return !keyA.empty() && keyA == keyB;
}

inline bool IsBrowserExecutable(const std::wstring& executable) {
    std::wstring stem = FileStemLower(executable);
    return stem == L"chrome" || stem == L"chrome_proxy" || stem == L"msedge" || stem == L"msedge_proxy" ||
           stem == L"samsunginternet" || stem == L"samsunginternet_proxy" || stem == L"whale" ||
           stem == L"whale_proxy" || stem == L"brave" || stem == L"brave_proxy";
}

// Searches Start Menu browser web-app folders for a .lnk matching the given PWA AppID (--app-id=<crx>).
inline std::wstring FindStartMenuShortcut(const std::wstring& appId, const std::wstring& executable) {
    std::wstring crx = ExtractCrxToken(appId);
    if (crx.empty()) return {};
    PWSTR roaming = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) || !roaming) return {};
    std::wstring programs = std::wstring(roaming) + L"\\Microsoft\\Windows\\Start Menu\\Programs\\";
    CoTaskMemFree(roaming);
    std::vector<std::wstring> dirs = {
        programs + L"Chrome Apps\\",
        programs + L"Edge Apps\\",
        programs + L"Samsung Internet Apps\\",
        programs + L"Samsung Internet\\",
        programs + L"Whale Apps\\",
        programs + L"Brave Apps\\",
        programs
    };
    std::wstring wantedToken = L"crx:" + crx;
    std::wstring wantedFamily = BrowserFamily(appId, executable);
    for (const auto& dir : dirs) {
        WIN32_FIND_DATAW fd{};
        HANDLE find = FindFirstFileW((dir + L"*.lnk").c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE) continue;
        std::wstring match;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring full = dir + fd.cFileName;
            if (CachedShortcutToken(full) == wantedToken) {
                // Prefer same browser family if multiple browsers installed the same PWA.
                if (match.empty() || wantedFamily.empty() ||
                    Lower(dir).find(wantedFamily) != std::wstring::npos) {
                    match = full;
                    if (!wantedFamily.empty() && Lower(dir).find(wantedFamily) != std::wstring::npos) break;
                }
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
        if (!match.empty()) return match;
    }
    return {};
}

}  // namespace otb::webapp
