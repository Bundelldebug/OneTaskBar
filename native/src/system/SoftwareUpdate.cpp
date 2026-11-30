#include "system/SoftwareUpdate.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <regex>

#include "core/Json.h"
#include "core/Log.h"

#ifndef OTB_PRODUCT
#define OTB_PRODUCT "0.0.0"
#endif

namespace otb {
namespace {

struct Release {
    std::array<int, 3> version{};
    std::string suffix;
    bool installer = false;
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

// HTTPS GET from api.github.com, 15 s limit, at most 8 MiB; nothing about this PC or its user is sent.
std::string Get(const wchar_t* path) {
    std::string body;
    HINTERNET session = WinHttpOpen(L"OneTaskBar-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return body;
    WinHttpSetTimeouts(session, 15000, 15000, 15000, 15000);
    HINTERNET connection = WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    DWORD status = 0, size = sizeof(status);
    if (request && WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n", DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        for (;;) {
            DWORD available = 0, read = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                body.clear();
                break;
            }
            if (available == 0) break;
            std::string chunk(available, '\0');
            if (body.size() + available > 8u * 1024 * 1024 || !WinHttpReadData(request, chunk.data(), available, &read) || read == 0) {
                body.clear();
                break;
            }
            body.append(chunk.data(), read);
        }
    }
    if (status != 200) Log("update", "request failed, status " + std::to_string(status));
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return body;
}

std::optional<Release> Read(const Json& entry) {
    std::wstring tag = entry["tag_name"].String();
    auto release = Parse(std::string(tag.begin(), tag.end()));
    if (!release) return release;
    for (const auto& asset : entry["assets"].Items())
        if (asset["name"].String() == L"OneTaskBar-Setup.exe") release->installer = true;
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
bool update::Beta() { return Installed().version[0] >= 10; }
bool update::FluidAvailable() { return Installed().version[0] >= 10; }
int update::EffectiveUi(int requested) { return FluidAvailable() ? requested : std::min(requested, 95); }

std::wstring update::FeedbackAddress(int uiVersion) {
    OSVERSIONINFOW system{};
    system.dwOSVersionInfoSize = sizeof(system);
    auto version = reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (version) version(&system);
    std::wstring body = L"## 무엇이 문제인가요?\n\n\n## 어떻게 하면 다시 나타나나요?\n\n\n## 기대한 동작\n\n\n---\n- One TaskBar 네이티브: " + Detail() +
                        (Beta() ? L" Beta" : L"") + L"\n- Windows: " + std::to_wstring(system.dwMajorVersion) + L"." + std::to_wstring(system.dwMinorVersion) + L"." +
                        std::to_wstring(system.dwBuildNumber) + L"\n- UI 버전: " + std::to_wstring(uiVersion) +
                        L"\n\n(스크린샷이나 영상에 개인 정보가 보이면 가려 주세요.)";
    return L"https://github.com/Bundelldebug/OneTaskBar/issues/new?title=" + Escape(L"[피드백] ") + L"&body=" + Escape(body);
}

std::wstring update::Check(bool betas) {
    std::string text = Get(betas ? L"/repos/Bundelldebug/OneTaskBar/releases?per_page=20" : L"/repos/Bundelldebug/OneTaskBar/releases/latest");
    if (text.empty()) return L"업데이트를 확인하지 못했습니다. 인터넷 연결을 확인해 주세요.";
    Json json = Json::Parse(text);
    std::optional<Release> best;
    bool beta = false;
    if (betas) {
        for (const auto& entry : json.Items()) {
            if (entry["draft"].Bool()) continue;
            auto release = Read(entry);
            if (!release || !release->installer || (best && !Newer(*release, *best))) continue;
            best = release;
            beta = entry["prerelease"].Bool();
        }
    } else {
        best = Read(json);
    }
    if (!best) return L"릴리스 정보를 읽지 못했습니다.";
    Log("update", "newest release " + std::to_string(best->version[0]) + "." + std::to_string(best->version[1]) + "." + std::to_string(best->version[2]) + " " +
                      best->suffix + (beta ? " beta" : "") + ", this build " OTB_PRODUCT);
    if (!Newer(*best, Installed())) return L"최신 버전을 사용 중입니다.";
    return L"새 버전 " + Shown(*best, true) + (beta ? L" Beta" : L"") + L"이 있습니다. 릴리스 페이지에서 받아 주세요.";
}

}  // namespace otb
