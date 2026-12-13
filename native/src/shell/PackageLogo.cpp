#include "shell/PackageLogo.h"

#include <windows.h>
#include <appmodel.h>

#include <algorithm>
#include <climits>
#include <cwctype>
#include <string>
#include <vector>

#include "core/Log.h"

namespace otb {

namespace {

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

std::wstring PackagePath(const std::wstring& family) {
    UINT32 count = 0, length = 0;
    if (GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !count) return {};
    std::vector<PWSTR> names(count);
    std::vector<wchar_t> buffer(length);
    if (GetPackagesByPackageFamily(family.c_str(), &count, names.data(), &length, buffer.data()) != ERROR_SUCCESS || !count) return {};
    UINT32 size = 0;
    if (GetPackagePathByFullName(names[0], &size, nullptr) != ERROR_INSUFFICIENT_BUFFER) return {};
    std::vector<wchar_t> path(size);
    if (GetPackagePathByFullName(names[0], &size, path.data()) != ERROR_SUCCESS) return {};
    return path.data();
}

std::string ReadSmallFile(const std::wstring& path, DWORD limit) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    DWORD size = GetFileSize(file, nullptr), read = 0;
    std::string data;
    if (size != INVALID_FILE_SIZE && size <= limit) {
        data.resize(size);
        ReadFile(file, data.data(), size, &read, nullptr);
        data.resize(read);
    }
    CloseHandle(file);
    return data;
}

// An attribute's value inside one start tag.
std::string Attribute(const std::string& tag, const std::string& name) {
    size_t at = 0;
    while ((at = tag.find(name + "=", at)) != std::string::npos) {
        bool start = at == 0 || tag[at - 1] == ' ' || tag[at - 1] == '\n' || tag[at - 1] == '\t' || tag[at - 1] == '\r';
        if (!start) {
            at += name.size();
            continue;
        }
        size_t open = at + name.size() + 1;
        if (open >= tag.size()) return {};
        char quote = tag[open];
        size_t close = tag.find(quote, open + 1);
        if (close == std::string::npos) return {};
        return tag.substr(open + 1, close - open - 1);
    }
    return {};
}

int TargetSize(const std::wstring& name) {
    std::wstring lower = Lower(name);
    size_t at = lower.find(L"targetsize-");
    if (at == std::wstring::npos) return -1;
    if (at > 0 && lower[at - 1] != L'.' && lower[at - 1] != L'_') return -1;
    at += 11;
    size_t end = at;
    while (end < lower.size() && iswdigit(lower[end])) ++end;
    if (end == at) return -1;
    if (end < lower.size() && lower[end] != L'.' && lower[end] != L'_') return -1;
    return std::stoi(lower.substr(at, end - at));
}

}  // namespace

std::wstring PackageFolder(const std::wstring& family) { return PackagePath(family); }

static std::wstring SelectLogoVariant(int& desired, std::wstring& basis) {
    size_t slash = basis.find_last_of(L'\\');
    std::wstring folder = basis.substr(0, slash + 1), file = basis.substr(slash + 1);
    std::wstring prefix = Lower(file.substr(0, file.find_last_of(L'.')) + L".");
    std::wstring best;
    int bestRank = INT_MAX;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((folder + L"*.png").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) return {};
    int seen = 0;
    do {
        std::wstring name = found.cFileName, lower = Lower(name);
        if (lower.rfind(prefix, 0) != 0 || lower.find(L"altform-unplated") == std::wstring::npos) continue;
        int pixels = TargetSize(name);
        if (pixels < 0) continue;
        int rank = pixels >= desired ? pixels - desired : 1000 + desired - pixels;
        if (rank < bestRank || (rank == bestRank && lower < Lower(best))) {
            bestRank = rank;
            best = name;
        }
    } while (++seen < 256 && FindNextFileW(search, &found));
    FindClose(search);
    return best.empty() ? L"" : folder + best;
}

std::wstring PackageLogoFile(const std::wstring& id, int desired) {
    desired = std::clamp(desired, 32, 256);
    size_t bang = id.find(L'!');
    if (bang == std::wstring::npos || bang == 0) return {};
    std::wstring root = PackagePath(id.substr(0, bang));
    if (root.empty()) return {};
    if (root.back() != L'\\') root += L'\\';
    std::string manifest = ReadSmallFile(root + L"AppxManifest.xml", 2097152);
    if (manifest.empty()) return {};
    std::string application = Narrow(id.substr(bang + 1));
    // The <Application Id="..."> element of this app, and its <uap:VisualElements ... Square44x44Logo="...">.
    size_t at = 0;
    std::string logo;
    while ((at = manifest.find("<Application", at)) != std::string::npos) {
        size_t end = manifest.find('>', at);
        if (end == std::string::npos) break;
        std::string tag = manifest.substr(at, end - at);
        if (_stricmp(Attribute(tag, "Id").c_str(), application.c_str()) == 0) {
            size_t close = manifest.find("</Application>", end);
            size_t visual = manifest.find("VisualElements", end);
            if (visual != std::string::npos && (close == std::string::npos || visual < close)) {
                size_t visualEnd = manifest.find('>', visual);
                logo = Attribute(manifest.substr(visual, visualEnd - visual), "Square44x44Logo");
            }
            break;
        }
        at = end;
    }
    if (logo.empty() || logo.find(':') != std::string::npos) return {};
    std::wstring basis = root + Widen(logo);
    std::replace(basis.begin(), basis.end(), L'/', L'\\');
    wchar_t full[MAX_PATH * 2];
    if (!GetFullPathNameW(basis.c_str(), ARRAYSIZE(full), full, nullptr)) return {};
    basis = full;
    if (Lower(basis).rfind(Lower(root), 0) != 0) return {};
    return SelectLogoVariant(desired, basis);
}

}  // namespace otb
