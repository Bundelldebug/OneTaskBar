#include "system/SoftwareUpdate.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <mutex>
#include <optional>
#include <regex>

#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"

#ifndef OTB_PRODUCT
#define OTB_PRODUCT "0.0.0"
#endif
#ifndef OTB_BETA
#define OTB_BETA 0
#endif

namespace otb {
namespace {

struct Release {
    std::array<int, 3> version{};
    std::string suffix;
    bool installer = false;
    update::Offer setup;
};

constexpr unsigned long long kMaxSetup = 64ull * 1024 * 1024;
const wchar_t* const kDownloadPrefix = L"https://github.com/Bundelldebug/OneTaskBar/releases/download/";
std::mutex pendingGuard;
update::Offer pending;

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    }
    ~Sha256() {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    bool Add(const char* data, DWORD size) { return hash && BCryptHashData(hash, PUCHAR(data), size, 0) == 0; }
    std::string Hex() {
        BYTE digest[32];
        if (!hash || BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) return std::string();
        std::string text;
        for (BYTE value : digest) {
            text += "0123456789abcdef"[value >> 4];
            text += "0123456789abcdef"[value & 15];
        }
        return text;
    }

private:
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
};

// "9.5.13-A1Z8", "v10.0.0-A1A9-beta" or "10.0.1 A1A1 Beta": the numbers, then one lowercase letter or a build code.
std::optional<Release> Parse(const std::string& text) {
    static const std::regex numbers(R"(^[vV]?(\d{1,6})\.(\d{1,6})\.(\d{1,6}))");
    static const std::regex code(R"(^[ _-]?([A-Za-z]\d[A-Za-z]\d)(?![A-Za-z0-9]))");
    static const std::regex letter(R"(^([a-z])(?![A-Za-z0-9]))");
    std::smatch match;
    if (!std::regex_search(text, match, numbers)) return std::nullopt;
    Release release;
    for (int i = 0; i < 3; ++i) release.version[i] = std::stoi(match[i + 1].str());
    std::string rest = match.suffix().str();
    if (std::regex_search(rest, match, code)) {
        release.suffix = match[1].str();
        for (char& c : release.suffix) c = char(std::toupper(static_cast<unsigned char>(c)));
    } else if (std::regex_search(rest, match, letter)) {
        release.suffix = match[1].str();
    }
    return release;
}

// Orders suffixes: none, then single letters, then build codes.
std::string SuffixKey(const std::string& suffix) {
    if (suffix.empty()) return "0";
    return (suffix.size() == 1 ? "1" : "2") + suffix;
}

bool Newer(const Release& first, const Release& second) {
    if (first.version != second.version) return first.version > second.version;
    return SuffixKey(first.suffix) > SuffixKey(second.suffix);
}

const Release& Installed() {
    static const Release installed = Parse(OTB_PRODUCT).value_or(Release{});
    return installed;
}

std::wstring Wide(const std::string& text) { return std::wstring(text.begin(), text.end()); }  // ASCII only

std::wstring Shown(const Release& release, bool detail) {
    std::wstring text = std::to_wstring(release.version[0]) + L"." + std::to_wstring(release.version[1]) + L"." + std::to_wstring(release.version[2]);
    if (release.suffix.size() == 1) text += Wide(release.suffix);
    else if (detail && !release.suffix.empty()) text += L" " + Wide(release.suffix);
    return text;
}

// HTTPS GET, 15 s limit per step; redirects stay HTTPS; nothing about this PC or its user is sent. `sink` takes the
// body piece by piece and returns false to give up. True when the whole body of a 200 answer was taken.
bool Fetch(const std::wstring& address, const wchar_t* headers, const std::function<bool(const char*, DWORD)>& sink) {
    URL_COMPONENTS parts{sizeof(parts)};
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return false;
    std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength + parts.dwExtraInfoLength);
    bool whole = false;
    HINTERNET session = WinHttpOpen(L"OneTaskBar-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 15000, 15000, 15000, 30000);
    HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    DWORD status = 0, size = sizeof(status);
    if (request && WinHttpSendRequest(request, headers, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        for (;;) {
            DWORD available = 0, read = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) break;
            if (available == 0) {
                whole = true;
                break;
            }
            std::string chunk(available, '\0');
            if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0 || !sink(chunk.data(), read)) break;
        }
    }
    if (status != 200) Log("update", "request failed, status " + std::to_string(status));
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return whole;
}

// From api.github.com, at most 8 MiB.
std::string Get(const wchar_t* path) {
    std::string body;
    bool whole = Fetch(std::wstring(L"https://api.github.com") + path, L"Accept: application/vnd.github+json\r\n", [&body](const char* data, DWORD size) {
        if (body.size() + size > 8u * 1024 * 1024) return false;
        body.append(data, size);
        return true;
    });
    if (!whole) body.clear();
    return body;
}

std::optional<Release> Read(const Json& entry) {
    std::wstring tag = entry["tag_name"].String();
    auto release = Parse(std::string(tag.begin(), tag.end()));
    if (!release) return release;
    uint32_t best = 0;
    for (const auto& asset : entry["assets"].Items()) {
        std::wstring name = asset["name"].String();
        uint32_t rank = otb_setup_rank(name.data(), name.size());
        if (rank <= best) continue;
        release->installer = true;
        std::wstring url = asset["browser_download_url"].String(), digest = asset["digest"].String();
        double size = asset["size"].Number(0);
        if (url.rfind(kDownloadPrefix, 0) != 0 || digest.rfind(L"sha256:", 0) != 0 || size <= 0 || size > double(kMaxSetup)) continue;
        best = rank;
        std::string hex;
        for (size_t i = 7; i < digest.size(); ++i) hex += char(std::tolower(int(digest[i] & 0x7f)));
        release->setup = update::Offer{url, hex, static_cast<unsigned long long>(size)};
    }
    return release;
}

// UTF-8 percent encoding (Uri.EscapeDataString).
std::wstring Escape(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), utf8.data(), length, nullptr, nullptr);
    std::wstring result;
    for (unsigned char c : utf8) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            result += wchar_t(c);
            continue;
        }
        const wchar_t* digits = L"0123456789ABCDEF";
        result += L'%';
        result += digits[c >> 4];
        result += digits[c & 15];
    }
    return result;
}

}  // namespace

std::wstring update::Current() { return Shown(Installed(), false); }
std::wstring update::Detail() { return Shown(Installed(), true); }
std::wstring update::Architecture() {
#if defined(__aarch64__)
    return L"ARM64";
#else
    return L"x64";
#endif
}
bool update::Beta() { return OTB_BETA != 0; }
bool update::FluidAvailable() { return Installed().version[0] >= 10; }
int update::EffectiveUi(int requested) { return FluidAvailable() ? requested : std::min(requested, 95); }

std::wstring update::FeedbackAddress(int uiVersion) {
    OSVERSIONINFOW system{};
    system.dwOSVersionInfoSize = sizeof(system);
    auto version = reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (version) version(&system);
    std::wstring body = L"## 무엇이 문제인가요?\n\n\n## 어떻게 하면 다시 나타나나요?\n\n\n## 기대한 동작\n\n\n---\n- One TaskBar: " + Detail() +
                        (Beta() ? L" Beta" : L"") + L" (" + Architecture() + L")\n- Windows: " + std::to_wstring(system.dwMajorVersion) + L"." + std::to_wstring(system.dwMinorVersion) + L"." +
                        std::to_wstring(system.dwBuildNumber) + L"\n- UI 버전: " + std::to_wstring(uiVersion) +
                        L"\n\n(스크린샷이나 영상에 개인 정보가 보이면 가려 주세요.)";
    return L"https://github.com/Bundelldebug/OneTaskBar/issues/new?title=" + Escape(L"[피드백] ") + L"&body=" + Escape(body);
}

std::wstring update::Check(bool betas) {
    // A beta build is offered the newer betas as well, whatever the setting says: the stable channel is older than it.
    betas = betas || Beta();
    std::string text = Get(betas ? L"/repos/Bundelldebug/OneTaskBar/releases?per_page=20" : L"/repos/Bundelldebug/OneTaskBar/releases/latest");
    if (text.empty()) return L"업데이트를 확인하지 못했습니다. 인터넷 연결을 확인해 주세요.";
    Json json = Json::Parse(text);
    std::optional<Release> best;
    bool beta = false;
    if (betas) {
        std::wstring latestStablePublished;
        for (const auto& entry : json.Items()) {
            if (entry["draft"].Bool() || entry["prerelease"].Bool()) continue;
            std::wstring published = entry["published_at"].String();
            if (published > latestStablePublished) latestStablePublished = std::move(published);
        }
        for (const auto& entry : json.Items()) {
            if (entry["draft"].Bool()) continue;
            bool isPre = entry["prerelease"].Bool();
            if (isPre && !latestStablePublished.empty() && entry["published_at"].String() < latestStablePublished) continue;
            auto release = Read(entry);
            if (!release || !release->installer || (best && !Newer(*release, *best))) continue;
            best = release;
            beta = isPre;
        }
    } else {
        best = Read(json);
    }
    if (!best) return L"릴리스 정보를 읽지 못했습니다.";
    Log("update", "newest release " + std::to_string(best->version[0]) + "." + std::to_string(best->version[1]) + "." + std::to_string(best->version[2]) + " " +
                      best->suffix + (beta ? " beta" : "") + ", this build " OTB_PRODUCT);
    bool newer = Newer(*best, Installed());
    {
        std::lock_guard<std::mutex> lock(pendingGuard);
        pending = newer ? best->setup : Offer{};
    }
    if (newer) Log("update", best->setup.Ready() ? "setup offered, " + std::to_string(best->setup.size) + " bytes" : std::string("no verifiable setup"));
    if (!newer) return L"최신 버전을 사용 중입니다.";
    return L"새 버전 " + Shown(*best, true) + (beta ? L" Beta" : L"") + L"이 있습니다.";
}

update::Offer update::Pending() {
    std::lock_guard<std::mutex> lock(pendingGuard);
    return pending;
}

std::wstring update::SetupFile() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_NO_PACKAGE_REDIRECTION, nullptr, &local))) return L"";
    std::wstring folder = std::wstring(local) + L"\\OneTaskBar\\Updates";
    CoTaskMemFree(local);
    return folder + L"\\OneTaskBar-Setup.exe";
}

bool update::Download(const Offer& offer, const std::wstring& file, const std::function<void(int)>& progress) {
    if (!offer.Ready() || offer.size > kMaxSetup || file.empty()) return false;
    std::wstring folder = file.substr(0, file.find_last_of(L'\\'));
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    HANDLE output = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE) return false;
    Sha256 sha;
    unsigned long long total = 0;
    int shown = -1;
    bool whole = Fetch(offer.url, L"Accept: */*\r\n", [&](const char* data, DWORD size) {
        total += size;
        DWORD written = 0;
        if (total > offer.size || !sha.Add(data, size) || !WriteFile(output, data, size, &written, nullptr) || written != size) return false;
        int percent = int(total * 100 / offer.size);
        if (percent != shown && progress) progress(shown = percent);
        return true;
    });
    CloseHandle(output);
    bool good = whole && total == offer.size && sha.Hex() == offer.sha256;
    if (!good) DeleteFileW(file.c_str());
    Log("update", std::string(good ? "download verified, " : "download refused, ") + std::to_string(total) + " bytes");
    return good;
}

std::string update::Hash(const std::wstring& file) {
    HANDLE input = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input == INVALID_HANDLE_VALUE) return std::string();
    Sha256 sha;
    std::string chunk(1 << 16, '\0');
    DWORD read = 0;
    BOOL ok = FALSE;
    while ((ok = ReadFile(input, chunk.data(), DWORD(chunk.size()), &read, nullptr)) && read > 0) sha.Add(chunk.data(), read);
    CloseHandle(input);
    return ok ? sha.Hex() : std::string();
}

bool update::DownloadSelfTest(const std::wstring& folder) {
    const wchar_t* path = L"/repos/Bundelldebug/OneTaskBar/releases/latest";
    std::string body = Get(path);
    if (body.empty()) return false;
    Sha256 sha;
    sha.Add(body.data(), DWORD(body.size()));
    Offer offer{std::wstring(L"https://api.github.com") + path, sha.Hex(), body.size()};
    std::wstring file = folder + L"\\download-test.bin";
    int last = 0;
    bool right = Download(offer, file, [&last](int percent) { last = percent; }) && Hash(file) == offer.sha256 && last == 100;
    Offer wrong = offer;
    wrong.sha256[0] = wrong.sha256[0] == '0' ? '1' : '0';
    bool refused = !Download(wrong, file, nullptr) && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES;
    wrong = offer;
    wrong.size -= 1;
    bool short_ = !Download(wrong, file, nullptr) && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES;
    Log("update", std::string("download test: verified ") + (right ? "1" : "0") + " wrong hash refused " + (refused ? "1" : "0") +
                      " wrong size refused " + (short_ ? "1" : "0"));
    return right && refused && short_;
}

}  // namespace otb
