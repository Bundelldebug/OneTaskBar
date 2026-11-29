#include "system/YouTubeArtwork.h"

#include <windows.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <mutex>

#include "core/Json.h"
#include "system/Sqlite.h"

namespace otb {

std::wstring LegacyDataFolder();

namespace youtube {
namespace {

std::wstring Lower(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

std::string Utf8(const std::wstring& text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size_t(std::max(0, length)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), length, nullptr, nullptr);
    return result;
}

bool Supported(const std::wstring& appId) {
    std::wstring id = Lower(appId);
    return id == L"internet" || id == L"internet.exe" || id == L"samsunginternet" || id == L"samsunginternet.exe";
}

// C# TrackKey: base64 of SHA-256 over "<app id in lower case>|<title>".
std::wstring TrackKey(const std::wstring& appId, const std::wstring& title) {
    std::string text = Utf8(Lower(appId) + L"|" + title);
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    BYTE digest[32]{};
    DWORD size = sizeof(digest);
    std::wstring result;
    if (CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        if (CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) {
            if (CryptHashData(hash, reinterpret_cast<const BYTE*>(text.data()), DWORD(text.size()), 0) &&
                CryptGetHashParam(hash, HP_HASHVAL, digest, &size, 0)) {
                wchar_t encoded[64]{};
                DWORD length = 64;
                if (CryptBinaryToStringW(digest, size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded, &length)) result = encoded;
            }
            CryptDestroyHash(hash);
        }
        CryptReleaseContext(provider, 0);
    }
    return result;
}

bool VideoCharacters(const std::string& id) {
    if (id.size() != 11) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

// C# VideoId: only https youtu.be/<id> and youtube.com/watch?v=<id> addresses name a video.
std::string VideoId(const std::string& address) {
    if (address.rfind("https://", 0) != 0) return "";
    size_t slash = address.find('/', 8);
    if (slash == std::string::npos) return "";
    std::string host = address.substr(8, slash - 8);
    for (auto& c : host) c = char(tolower(static_cast<unsigned char>(c)));
    std::string rest = address.substr(slash);
    size_t fragment = rest.find('#');
    if (fragment != std::string::npos) rest.resize(fragment);
    size_t query = rest.find('?');
    std::string path = rest.substr(0, query);
    std::string value;
    if (host == "youtu.be") {
        value = path.substr(1);
        if (!value.empty() && value.back() == '/') value.pop_back();
    } else if (host == "www.youtube.com" || host == "youtube.com" || host == "m.youtube.com") {
        if (path != "/watch" || query == std::string::npos) return "";
        size_t at = query + 1;
        while (at < rest.size()) {
            size_t end = rest.find('&', at);
            if (end == std::string::npos) end = rest.size();
            if (rest.compare(at, 2, "v=") == 0) {
                value = rest.substr(at + 2, end - at - 2);
                break;
            }
            at = end + 1;
        }
    }
    return VideoCharacters(value) ? value : "";
}

void __cdecl VideoKey(void* context, int count, void** values) {
    Sqlite& sql = Sqlite::Library();
    if (count == 1 && values) {
        const unsigned char* text = sql.valueText(values[0]);
        int size = sql.valueBytes(values[0]);
        if (text && size > 0 && size <= 8192) {
            std::string id = VideoId(std::string(reinterpret_cast<const char*>(text), size_t(size)));
            if (!id.empty()) {
                sql.resultText(context, id.data(), int(id.size()), Sqlite::Transient());
                return;
            }
        }
    }
    sql.resultNull(context);
}

// A query that runs longer than 60 ms is given up (C#'s progress handler).
int __cdecl TooLong(void* started) { return GetTickCount64() - *static_cast<ULONGLONG*>(started) > 60 ? 1 : 0; }

// The one video whose history entry carries exactly this title; empty for none or several. `locked` reports that
// the browser held the file, so a read without its locks may be tried.
std::string Query(const std::wstring& file, const std::wstring& title, bool unlocked, bool& locked) {
    Sqlite& sql = Sqlite::Library();
    locked = false;
    std::string path = Utf8(file);
    if (unlocked) {
        wchar_t address[2084]{};
        DWORD length = 2084;
        if (FAILED(UrlCreateFromPathW(file.c_str(), address, &length, 0))) return "";
        path = Utf8(address) + "?mode=ro&nolock=1";
    }
    void* database = nullptr;
    void* statement = nullptr;
    std::string video;
    ULONGLONG started = GetTickCount64();
    int status = sql.open(path.c_str(), &database, unlocked ? 65 : 1, nullptr);
    if (status == 0) {
        sql.busy(database, 20);
        sql.progress(database, 2000, TooLong, &started);
        status = sql.create(database, "one_taskbar_video", 1, 2049, nullptr, VideoKey, nullptr, nullptr, nullptr);
    }
    if (status == 0) {
        const char* select =
            "SELECT DISTINCT one_taskbar_video(url) AS video FROM urls "
            "WHERE (title=?1 OR title=?2) AND one_taskbar_video(url) IS NOT NULL LIMIT 2";
        status = sql.prepare(database, select, -1, &statement, nullptr);
    }
    if (status == 0) {
        std::string plain = Utf8(title), suffixed = plain + " - YouTube";
        sql.bind(statement, 1, plain.data(), int(plain.size()), Sqlite::Transient());
        sql.bind(statement, 2, suffixed.data(), int(suffixed.size()), Sqlite::Transient());
        int rows = 0;
        started = GetTickCount64();
        while ((status = sql.step(statement)) == 100) {
            ++rows;
            if (sql.columnBytes(statement, 0) != 11) continue;
            video.assign(reinterpret_cast<const char*>(sql.columnText(statement, 0)), 11);
        }
        if (status != 101 || rows != 1) video.clear();
    }
    locked = status == 5;
    if (statement) sql.finalize(statement);
    if (database) sql.close(database);
    return video;
}

// A rollback-mode database nobody is writing: its size, time and header. Empty otherwise.
std::string StableStamp(const std::wstring& file) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    auto size = [&](const std::wstring& path) -> long long {
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)) return -1;
        return (static_cast<long long>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
    };
    auto prefix = [](const std::wstring& path, BYTE* data, DWORD count) {
        HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        DWORD read = 0;
        bool whole = ReadFile(handle, data, count, &read, nullptr) && read == count;
        CloseHandle(handle);
        return whole;
    };
    if (size(file + L"-wal") > 0) return "";
    if (size(file + L"-journal") > 0) {
        BYTE start[8]{};
        if (!prefix(file + L"-journal", start, 8) || std::any_of(start, start + 8, [](BYTE value) { return value != 0; })) return "";
    }
    BYTE header[100]{};
    if (!prefix(file, header, 100) || header[18] != 1 || header[19] != 1) return "";
    long long length = size(file);
    if (length < 0) return "";
    return std::to_string(length) + "|" + std::to_string(attributes.ftLastWriteTime.dwHighDateTime) + "|" +
           std::to_string(attributes.ftLastWriteTime.dwLowDateTime) + "|" + std::string(reinterpret_cast<char*>(header), 100);
}

std::wstring History() {
    wchar_t user[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"USERPROFILE", user, MAX_PATH)) return L"";
    std::wstring root = std::wstring(user) + L"\\AppData\\Local\\Samsung\\Internet\\User Data";
    std::wstring profile = Json::ReadFile(root + L"\\Local State")["profile"]["last_used"].String();
    bool numbered = profile.size() > 8 && profile.rfind(L"Profile ", 0) == 0 && profile.find_first_not_of(L"0123456789", 8) == std::wstring::npos;
    if (!numbered) profile = L"Default";
    return root + L"\\" + profile + L"\\History";
}

std::string Find(const std::wstring& file, const std::wstring& title) {
    if (!Sqlite::Library().ready || title.empty() || title.size() > 1024 || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return "";
    bool locked = false;
    std::string video = Query(file, title, false, locked);
    if (!video.empty() || !locked) return video;
    // Chromium can hold an exclusive lock between writes: read a stable file only, never write or copy it.
    std::string before = StableStamp(file);
    if (before.empty()) return "";
    video = Query(file, title, true, locked);
    return StableStamp(file) == before ? video : "";
}

std::vector<unsigned char> Download(const std::string& id) {
    std::vector<unsigned char> result;
    if (!VideoCharacters(id)) return result;
    HINTERNET session = WinHttpOpen(L"OneTaskBar", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!session) return result;
    WinHttpSetTimeouts(session, 2200, 2200, 1500, 1500);
    HINTERNET connection = WinHttpConnect(session, L"i.ytimg.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    for (const char* name : {"maxresdefault", "sddefault"}) {
        if (!connection || !result.empty()) break;
        std::string address = "/vi/" + id + "/" + name + ".jpg";
        std::wstring wide(address.begin(), address.end());
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", wide.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
        if (!request) continue;
        DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION;
        WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled));
        DWORD status = 0, size = sizeof(status);
        wchar_t type[64]{};
        DWORD typeSize = sizeof(type) - sizeof(wchar_t);
        if (WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr) &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr) &&
            status == 200 && WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_TYPE, nullptr, type, &typeSize, nullptr) &&
            _wcsnicmp(type, L"image/", 6) == 0) {
            std::vector<unsigned char> data;
            unsigned char buffer[16384];
            DWORD read = 0;
            bool whole = false;
            while (data.size() <= 2097152 && WinHttpReadData(request, buffer, sizeof(buffer), &read)) {
                if (!read) {
                    whole = true;
                    break;
                }
                data.insert(data.end(), buffer, buffer + read);
            }
            if (whole && data.size() > 1024 && data.size() <= 2097152) result = std::move(data);
        }
        WinHttpCloseHandle(request);
    }
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return result;
}

}  // namespace

bool Allowed(const std::wstring& appId, const std::wstring& title) {
    if (!Supported(appId)) return false;
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (settings["YouTubeHighResArtwork"].Bool(false)) return true;
    std::wstring track = settings["YouTubeArtworkTrack"].String();
    return !track.empty() && track == TrackKey(appId, title);
}

std::vector<unsigned char> Read(const std::wstring& appId, const std::wstring& title) {
    if (!Allowed(appId, title)) return {};
    // Every media surface follows its own session: the first one fetches, the others wait and share the picture.
    static std::mutex gate;
    static std::wstring cachedKey;
    static std::vector<unsigned char> cached;
    std::lock_guard<std::mutex> lock(gate);
    std::wstring key = appId + L"|" + title;
    if (key == cachedKey && !cached.empty()) return cached;
    std::string video = Find(History(), title);
    if (video.empty()) return {};
    std::vector<unsigned char> bytes = Download(video);
    if (!bytes.empty()) {
        cachedKey = key;
        cached = bytes;
    }
    return bytes;
}

}  // namespace youtube
}  // namespace otb
