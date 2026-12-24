#include "system/AppCatalog.h"

#include <windows.h>
#include <appmodel.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propsys.h>
#include <propkey.h>

#include <algorithm>
#include <cwctype>
#include <map>

#include "core/Com.h"
#include "shell/Icons.h"

namespace otb {

namespace {

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(std::towlower(c));
    return text;
}

std::wstring Name(IShellItem* item, SIGDN form) {
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(form, &raw)) || !raw) return {};
    std::wstring result = raw;
    CoTaskMemFree(raw);
    return result;
}

// InternetShortcuts.Folder, for every shortcut under one Start menu "Programs" folder: its shown name (and file name)
// to the first folder below Programs.
void Shortcuts(const std::wstring& root, const std::wstring& below, std::map<std::wstring, std::wstring>& found, int& remaining) {
    WIN32_FIND_DATAW entry;
    std::wstring here = below.empty() ? root : root + L"\\" + below;
    HANDLE find = FindFirstFileW((here + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring file = entry.cFileName;
        if (file == L"." || file == L"..") continue;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) Shortcuts(root, below.empty() ? file : below + L"\\" + file, found, remaining);
            continue;
        }
        size_t dot = file.find_last_of(L'.');
        if (dot == std::wstring::npos || below.empty() || --remaining < 0) continue;
        std::wstring extension = Lower(file.substr(dot));
        if (extension != L".lnk" && extension != L".url" && extension != L".appref-ms") continue;
        std::wstring top = below.substr(0, below.find(L'\\'));
        found.emplace(Lower(file.substr(0, dot)), top);
        // The name Windows shows can differ from the file name (localized shortcuts).
        Com<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName((here + L"\\" + file).c_str(), nullptr, __uuidof(IShellItem), item.PutVoid())) && item) {
            std::wstring shown = Name(item.Get(), SIGDN_NORMALDISPLAY);
            if (!shown.empty()) found.emplace(Lower(shown), top);
        }
    } while (FindNextFileW(find, &entry));
    FindClose(find);
}

std::map<std::wstring, std::wstring> StartMenuFolders() {
    std::map<std::wstring, std::wstring> found;
    int remaining = 1024;
    for (REFKNOWNFOLDERID id : {FOLDERID_Programs, FOLDERID_CommonPrograms}) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) Shortcuts(path, L"", found, remaining);
        CoTaskMemFree(path);
    }
    return found;
}

// AppCategories.Contains: short Latin words must stand alone ("git" is not in "digital").
bool Contains(const std::wstring& text, const std::wstring& word) {
    size_t at = text.find(word);
    if (word.size() > 4 || std::any_of(word.begin(), word.end(), [](wchar_t c) { return c > 127; })) return at != std::wstring::npos;
    while (at != std::wstring::npos) {
        bool before = at == 0 || !std::iswalpha(text[at - 1]);
        size_t end = at + word.size();
        bool after = end >= text.size() || !std::iswalpha(text[end]);
        if (before && after) return true;
        at = text.find(word, at + 1);
    }
    return false;
}

// The order is the order a name is tried in, so a more specific kind goes first.
const std::vector<std::vector<const wchar_t*>> kKinds = {
    {L"삼성", L"samsung", L"galaxy", L"갤럭시", L"bixby", L"knox", L"smartthings", L"smart switch", L"quick share"},
    {L"개발", L"visual studio", L"vscode", L"code", L"git", L"github", L"python", L"node", L"java", L"android studio", L"docker", L"terminal",
     L"powershell", L"cmd", L"wsl", L"sdk", L"jetbrains", L"intellij", L"pycharm", L"postman", L"sublime", L"unity", L"cursor", L"claude"},
    {L"브라우저", L"chrome", L"edge", L"firefox", L"whale", L"웨일", L"brave", L"opera", L"vivaldi", L"internet", L"인터넷", L"browser", L"브라우저"},
    {L"게임", L"steam", L"epic games", L"game", L"게임", L"riot", L"league of legends", L"valorant", L"minecraft", L"blizzard", L"battle.net", L"ubisoft",
     L"origin", L"xbox", L"nvidia geforce", L"roblox"},
    {L"소셜", L"kakao", L"카카오", L"discord", L"telegram", L"line", L"slack", L"teams", L"zoom", L"whatsapp", L"메신저", L"messenger", L"skype", L"wechat",
     L"signal"},
    {L"Office", L"word", L"excel", L"powerpoint", L"outlook", L"onenote", L"access", L"publisher", L"한글", L"hwp", L"hancom", L"한컴", L"office",
     L"acrobat", L"pdf", L"notion", L"obsidian", L"메모", L"memo", L"notes", L"onedrive"},
    {L"미디어", L"music", L"spotify", L"vlc", L"media player", L"potplayer", L"video", L"영화", L"tv", L"youtube", L"netflix", L"photos", L"사진", L"gallery",
     L"갤러리", L"camera", L"카메라", L"podcast", L"음악", L"player", L"플레이어", L"recorder", L"녹음", L"sharex", L"obs", L"audacity", L"premiere",
     L"capcut", L"clip studio"},
    {L"디자인", L"photoshop", L"illustrator", L"figma", L"paint", L"krita", L"blender", L"gimp", L"lightroom", L"canva", L"sketch", L"penup",
     L"after effects", L"davinci", L"디자인", L"studio"},
    {L"유틸리티", L"settings", L"설정", L"calculator", L"계산기", L"notepad", L"메모장", L"cleaner", L"clean", L"manager", L"tool", L"도구", L"utility",
     L"update", L"업데이트", L"diagnos", L"drive", L"backup", L"zip", L"7-zip", L"winrar", L"everything", L"registry", L"restore", L"recovery", L"defender",
     L"보안", L"security", L"antivirus", L"vpn", L"remote", L"원격", L"files", L"파일", L"explorer", L"탐색기", L"task", L"작업", L"snipping", L"캡처",
     L"clock", L"시계", L"weather", L"날씨", L"map", L"지도", L"store", L"스토어", L"help", L"도움말", L"feedback", L"피드백", L"tips", L"팁", L"support",
     L"지원"},
};

std::wstring ExpandEnv(const std::wstring& path) {
    if (path.find(L'%') == std::wstring::npos) return path;
    wchar_t expanded[MAX_PATH * 4]{};
    DWORD len = ExpandEnvironmentStringsW(path.c_str(), expanded, ARRAYSIZE(expanded));
    return (len > 0 && len < ARRAYSIZE(expanded)) ? std::wstring(expanded) : path;
}

bool IsLocalPath(const std::wstring& path) {
    return path.size() > 3 && std::iswalpha(path[0]) && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
}

bool PackagedId(const std::wstring& id) {
    return id.find(L'!') != std::wstring::npos && id.find(L'\\') == std::wstring::npos && id.find(L'/') == std::wstring::npos;
}

// Returns false only when Windows explicitly reports zero installed packages for the family.
bool PackageInstalled(const std::wstring& appId) {
    size_t bang = appId.find(L'!');
    if (bang == std::wstring::npos || bang == 0) return true;
    std::wstring family = appId.substr(0, bang);
    UINT32 count = 0, length = 0;
    LONG rc = GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &length, nullptr);
    if (rc == ERROR_SUCCESS && count == 0) return false;
    return true;
}

std::wstring ResolveKnownFolderPath(const std::wstring& id) {
    if (id.size() < 40 || id[0] != L'{') return {};
    size_t close = id.find(L'}');
    if (close == std::wstring::npos || close + 1 >= id.size() || id[close + 1] != L'\\') return {};
    GUID folderId{};
    if (FAILED(CLSIDFromString(id.substr(0, close + 1).c_str(), &folderId))) return {};
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(folderId, 0, nullptr, &base)) || !base) return {};
    std::wstring resolved = std::wstring(base) + id.substr(close + 1);
    CoTaskMemFree(base);
    return resolved;
}

std::wstring ReadItemTarget(IShellItem* item) {
    Com<IShellItem2> item2;
    if (FAILED(item->QueryInterface(__uuidof(IShellItem2), item2.PutVoid())) || !item2) return {};
    PWSTR raw = nullptr;
    std::wstring result;
    if (SUCCEEDED(item2->GetString(PKEY_Link_TargetParsingPath, &raw)) && raw) {
        result = ExpandEnv(raw);
        CoTaskMemFree(raw);
    }
    return result;
}

// Validates that an enumerated AppsFolder item still points to an installed app and populates app.target.
bool ResolveLiveItem(IShellItem* item, InstalledApp& app) {
    if (PackagedId(app.appId)) return PackageInstalled(app.appId);
    std::wstring target = ReadItemTarget(item);
    if (!target.empty()) {
        if (!catalog::LiveTarget(target)) return false;
        app.target = Icons::ResolveUpdatedPath(target);
        return true;
    }
    if (IsLocalPath(app.appId)) {
        if (!catalog::LiveTarget(app.appId)) return false;
        app.target = Icons::ResolveUpdatedPath(app.appId);
        return true;
    }
    if (app.appId.front() == L'{') {
        std::wstring resolved = ResolveKnownFolderPath(app.appId);
        if (!resolved.empty()) {
            if (!catalog::LiveTarget(resolved)) return false;
            app.target = Icons::ResolveUpdatedPath(resolved);
        }
    }
    return true;
}

}  // namespace

bool catalog::LiveTarget(const std::wstring& raw) {
    std::wstring path = ExpandEnv(raw);
    if (!IsLocalPath(path)) return true;
    wchar_t root[4] = {path[0], L':', L'\\', L'\0'};
    if (GetDriveTypeW(root) != DRIVE_FIXED) return true;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    std::wstring updated = Icons::ResolveUpdatedPath(path);
    return updated != path && GetFileAttributesW(updated.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::vector<InstalledApp> catalog::Read() {
    std::vector<InstalledApp> apps;
    Com<IShellItem> folder;
    Com<IEnumShellItems> items;
    if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, __uuidof(IShellItem), folder.PutVoid())) || !folder ||
        FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), items.PutVoid())) || !items)
        return apps;
    auto folders = StartMenuFolders();
    while (apps.size() < 4096) {
        Com<IShellItem> item;
        ULONG fetched = 0;
        if (items->Next(1, item.Put(), &fetched) != S_OK || !fetched) break;
        InstalledApp app;
        app.name = Name(item.Get(), SIGDN_NORMALDISPLAY);
        app.appId = Name(item.Get(), SIGDN_PARENTRELATIVEPARSING);
        if (app.name.empty() || app.appId.empty()) continue;
        if (!ResolveLiveItem(item.Get(), app)) continue;
        auto found = folders.find(Lower(app.name));
        // Packaged apps have no shortcut of their own.
        if (found != folders.end() && app.appId.find(L'!') == std::wstring::npos) app.folder = found->second;
        apps.push_back(std::move(app));
    }
    std::stable_sort(apps.begin(), apps.end(), [](const InstalledApp& a, const InstalledApp& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    return apps;
}

std::wstring catalog::Kind(const std::wstring& name, const std::wstring& key) {
    std::wstring text = Lower(name + L" " + key);
    for (const auto& kind : kKinds)
        for (size_t i = 1; i < kind.size(); ++i)
            if (Contains(text, kind[i])) return kind[0];
    return {};
}

}  // namespace otb
