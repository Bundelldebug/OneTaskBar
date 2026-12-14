#include "shell/PhoneCompanion.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <functional>
#include <sstream>
#include <vector>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/Graphics.h"

namespace otb {

namespace {

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

bool Has(const std::wstring& text, const wchar_t* part) { return text.find(part) != std::wstring::npos; }

std::wstring Clean(const std::wstring& value, size_t length = 120) {
    std::wstring result;
    for (wchar_t c : value) {
        if (result.size() >= length) break;
        if (!std::iswcntrl(c)) result += c;
    }
    size_t first = result.find_first_not_of(L' '), last = result.find_last_not_of(L' ');
    return first == std::wstring::npos ? L"" : result.substr(first, last - first + 1);
}

// Every node of an adaptive card under `node` (items, columns, images), as PhoneCompanion.Nodes.
void Nodes(const Json& node, std::vector<const Json*>& out, int depth = 0) {
    if (depth > 9 || node.Type() != Json::Kind::Object) return;
    out.push_back(&node);
    for (const char* field : {"items", "columns", "images"}) {
        int count = 0;
        for (const auto& child : node[field].Items()) {
            if (++count > 40) break;
            Nodes(child, out, depth + 1);
        }
    }
}

std::wstring Text(const Json& node, const char* key) { return node[key].String(); }

std::wstring Unescape(const std::wstring& value) {
    std::wstring copy = value;
    DWORD size = DWORD(copy.size() + 1);
    std::vector<wchar_t> buffer(copy.begin(), copy.end());
    buffer.push_back(0);
    if (SUCCEEDED(UrlUnescapeW(buffer.data(), nullptr, nullptr, URL_UNESCAPE_INPLACE))) return buffer.data();
    (void)size;
    return value;
}

bool ParseGuid(const std::wstring& text, std::wstring& canonical) {
    GUID id;
    std::wstring braced = text.front() == L'{' ? text : L"{" + text + L"}";
    if (FAILED(CLSIDFromString(braced.c_str(), &id))) return false;
    wchar_t out[64];
    StringFromGUID2(id, out, 64);
    canonical = Lower(std::wstring(out).substr(1, 36));
    return true;
}

// Only ms-phone links to the generic Phone Link pages, carrying at most the device id (PhoneCompanion.SafeAction).
std::wstring SafeAction(const std::wstring& value) {
    if (value.empty() || value.size() > 4096) return {};
    std::wstring lower = Lower(value);
    if (lower.rfind(L"ms-phone:", 0) != 0) return {};
    std::wstring rest = value.substr(9);
    size_t question = rest.find(L'?');
    std::wstring route = Lower(rest.substr(0, question));
    while (!route.empty() && route.front() == L'/') route.erase(route.begin());
    while (!route.empty() && route.back() == L'/') route.pop_back();
    static const wchar_t* allowed[] = {L"", L"messages", L"calling", L"photos", L"filetransfer", L"remoting"};
    if (std::none_of(std::begin(allowed), std::end(allowed), [&](const wchar_t* r) { return route == r; })) return {};
    std::map<std::wstring, std::wstring> query;
    if (question != std::wstring::npos) {
        std::wstringstream pairs(rest.substr(question + 1));
        std::wstring pair;
        while (std::getline(pairs, pair, L'&')) {
            size_t equals = pair.find(L'=');
            if (equals != std::wstring::npos) query[Lower(Unescape(pair.substr(0, equals)))] = Unescape(pair.substr(equals + 1));
        }
    }
    if (route == L"remoting" && query[L"packagename"] != L"yourphone.phonescreen") return {};
    std::wstring result = L"ms-phone:" + route + L"?ref=OneTaskBar";
    std::wstring device;
    if (query.count(L"deviceid") && !query[L"deviceid"].empty() && ParseGuid(query[L"deviceid"], device)) result += L"&deviceid=" + device;
    if (route == L"remoting") result += L"&packagename=yourphone.phonescreen";
    return result;
}

std::wstring RouteOf(const std::wstring& safe) {
    std::wstring rest = safe.substr(9);
    return rest.substr(0, rest.find(L'?'));
}

// Unknown is shown as an ordinary battery, never as a charging claim (PhoneCompanion.ChargingState).
int ChargingState(const std::wstring& text) {
    if (Has(text, L"not charging") || Has(text, L"notcharging") || Has(text, L"discharging") || Has(text, L"충전 중 아님") ||
        Has(text, L"충전중 아님") || Has(text, L"충전 아님") || Has(text, L"충전하지") || Has(text, L"충전 안") || Has(text, L"충전 중이 아") ||
        Has(text, L"배터리 사용"))
        return 0;
    if (Has(text, L"charging") || Has(text, L"충전 중") || Has(text, L"충전중")) return 1;
    return -1;
}

Com<IWICBitmapSource> DecodeDataUri(const std::wstring& uri) {
    Com<IWICBitmapSource> result;
    size_t start = Lower(uri).find(L";base64,");
    if (start == std::wstring::npos) return result;
    std::wstring data = uri.substr(start + 8);
    DWORD size = 0;
    if (!CryptStringToBinaryW(data.c_str(), DWORD(data.size()), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || !size) return result;
    std::vector<BYTE> bytes(size);
    if (!CryptStringToBinaryW(data.c_str(), DWORD(data.size()), CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr)) return result;
    Com<IStream> stream;
    *stream.Put() = SHCreateMemStream(bytes.data(), size);
    if (!stream) return result;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())))
        return result;
    // Copy the pixels so the bitmap no longer needs the stream.
    Com<IWICBitmap> copy;
    if (SUCCEEDED(wic->CreateBitmapFromSource(frame.Get(), WICBitmapCacheOnLoad, copy.Put()))) result = copy.As<IWICBitmapSource>();
    return result;
}

static PhoneSnapshot ParsePhoneRoutes(Json& root, auto& body, int& nameIndex, auto& result) {
    for (int i = 0; i < nameIndex && !result.image; ++i) {
        std::vector<const Json*> nodes;
        Nodes(*body[i], nodes);
        for (const auto* node : nodes) {
            std::wstring url = Text(*node, "url");
            if (Text(*node, "type") == L"Image" && Lower(url).rfind(L"data:image/", 0) == 0 && url.size() <= 524288) {
                result.image = DecodeDataUri(url);
                break;
            }
        }
    }
    std::vector<const Json*> all;
    for (const auto* node : body) Nodes(*node, all);
    int seen = 0;
    for (const auto* node : all) {
        if (++seen > 300) break;
        std::wstring safe = SafeAction(Text((*node)["selectAction"], "url"));
        if (safe.empty()) continue;
        std::wstring route = RouteOf(safe);
        if (route.empty() || route == L"remoting") continue;
        if (!result.actions.count(route)) result.actions[route] = safe;
    }
    int companions = 0;
    for (const auto& action : root["companionActions"].Items()) {
        if (++companions > 12) break;
        std::wstring safe = SafeAction(Text(action, "url"));
        if (safe.empty()) continue;
        std::wstring route = RouteOf(safe);
        if (route.empty()) result.actions[L"open"] = safe;
        else if (route == L"remoting") result.actions[L"screen"] = safe;
    }
    return result;
}

static void ReadPhoneConnection(auto& result, auto& status) {
    std::wstring connection, bluetooth;
    for (const auto* node : status) {
        if (Text(*node, "type") != L"Image") continue;
        std::wstring alt = Clean(Text(*node, "altText"));
        if (connection.empty() && !alt.empty()) connection = alt;
        if (bluetooth.empty() && Has(Lower(Text(*node, "altText")), L"bluetooth")) bluetooth = Lower(Text(*node, "altText"));
    }
    result.status = connection.empty() ? L"Phone Link에서 받은 연결 정보" : connection;
    std::wstring lower = Lower(result.status);
    if (Has(lower, L"disconnected") || Has(lower, L"not connected") || Has(lower, L"연결되지") || Has(lower, L"연결 안") || Has(lower, L"연결 끊"))
        result.connected = 0;
    else if (Has(lower, L"connected") || Has(lower, L"연결됨"))
        result.connected = 1;
    if (!bluetooth.empty()) {
        if (Has(bluetooth, L"꺼져") || Has(bluetooth, L"off")) result.bluetooth = 0;
        else if (Has(bluetooth, L"켜져") || Has(bluetooth, L"on")) result.bluetooth = 1;
    }
    std::wstring descriptions;
    for (const auto* node : status) {
        if (Text(*node, "type") == L"TextBlock" && result.battery.empty()) {
            std::wstring text = Clean(Text(*node, "text"));
            if (!text.empty() && text.back() == L'%') {
                std::wstring digits = Clean(text.substr(0, text.size() - 1));
                if (!digits.empty() && digits.size() <= 3 && std::all_of(digits.begin(), digits.end(), iswdigit) && std::stoi(digits) <= 100)
                    result.battery = digits + L"%";
            }
        }
        for (const char* key : {"altText", "text", "url"}) {
            std::wstring value = Text(*node, key);
            if (!value.empty() && Lower(value).rfind(L"data:", 0) != 0) descriptions += Lower(value) + L" ";
        }
    }
    result.charging = ChargingState(descriptions);
}

PhoneSnapshot Parse(const std::string& json, FILETIME stamp) {
    PhoneSnapshot empty;
    if (json.empty() || json.size() > 1048576) return empty;
    Json root = Json::Parse(json);
    std::vector<const Json*> body;
    for (const auto& node : root["body"].Items()) {
        if (body.size() >= 12) break;
        body.push_back(&node);
    }
    int nameIndex = -1;
    for (size_t i = 0; i < body.size(); ++i)
        if (Text(*body[i], "type") == L"TextBlock" && !Clean(Text(*body[i], "text")).empty()) {
            nameIndex = int(i);
            break;
        }
    if (nameIndex < 0) return empty;
    PhoneSnapshot result;
    result.name = Clean(Text(*body[nameIndex], "text"), 80);
    result.available = true;
    result.updated = stamp;
    std::vector<const Json*> status;
    for (size_t i = nameIndex + 1; i < body.size(); ++i)
        if (Text(*body[i], "type") == L"ColumnSet") {
            Nodes(*body[i], status);
            break;
        }
    ReadPhoneConnection(result, status);
    return ParsePhoneRoutes(root, body, nameIndex, result);
}

struct Cache {
    std::wstring path;
    FILETIME stamp{};
    PhoneSnapshot value;
    bool valid = false;
};

}  // namespace

Cache& PhoneCache() {
    static Cache cache;
    return cache;
}

void ClearPhone() { PhoneCache() = Cache{}; }

PhoneSnapshot ReadPhone(bool force) {
    Cache& cache = PhoneCache();
    wchar_t* local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return {};
    std::wstring path = std::wstring(local) + L"\\Packages\\Microsoft.YourPhone_8wekyb3d8bbwe\\LocalState\\StartMenu\\StartMenuCompanion.json";
    CoTaskMemFree(local);
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) || info.nFileSizeHigh || info.nFileSizeLow > 1048576) return {};
    if (!force && cache.valid && cache.path == path && CompareFileTime(&cache.stamp, &info.ftLastWriteTime) == 0) return cache.value;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    std::string json(info.nFileSizeLow, '\0');
    DWORD read = 0;
    ReadFile(file, json.data(), info.nFileSizeLow, &read, nullptr);
    CloseHandle(file);
    json.resize(read);
    // A UTF-8 byte order mark is not JSON.
    if (json.size() >= 3 && json.compare(0, 3, "\xEF\xBB\xBF") == 0) json.erase(0, 3);
    PhoneSnapshot value = Parse(json, info.ftLastWriteTime);
    if (value.available) {
        cache.path = path;
        cache.stamp = info.ftLastWriteTime;
        cache.value = value;
        cache.valid = true;
    }
    return value;
}

}  // namespace otb
