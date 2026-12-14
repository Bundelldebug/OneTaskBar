#include "core/Json.h"

#include <windows.h>

#include <cstdio>
#include <map>
#include <mutex>
#include <cstdlib>

#include "core/Log.h"
#include "core/RustCore.h"

namespace otb {

struct Json::Parser {
    const std::string& s;
    size_t i = 0;

    void Space() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    }
    bool Literal(const char* word) {
        size_t n = std::char_traits<char>::length(word);
        if (s.compare(i, n, word) != 0) return false;
        i += n;
        return true;
    }
    bool StringValue(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        uint8_t stackBuf[512];
        size_t outLen = 0, nextPos = 0;
        int rc = otb_json_unescape_string(reinterpret_cast<const uint8_t*>(s.data()), s.size(), i,
                                          stackBuf, sizeof(stackBuf), &outLen, &nextPos);
        if (rc == 1) {
            out.append(reinterpret_cast<const char*>(stackBuf), outLen);
            i = nextPos;
            return true;
        }
        if (rc == 0) return false;
        size_t cap = std::max<size_t>(1024, s.size() - i);
        std::string heapBuf(cap, '\0');
        rc = otb_json_unescape_string(reinterpret_cast<const uint8_t*>(s.data()), s.size(), i,
                                      reinterpret_cast<uint8_t*>(heapBuf.data()), heapBuf.size(), &outLen, &nextPos);
        if (rc != 1) return false;
        out.append(heapBuf.data(), outLen);
        i = nextPos;
        return true;
    }
private:
    Json ParseLiteral(int& depth, Json& value, char& c) {
        if (c == '[') {
            ++i;
            value.kind = Kind::Array;
            Space();
            if (i < s.size() && s[i] == ']') { ++i; return value; }
            while (i < s.size()) {
                value.items.push_back(Value(depth + 1));
                Space();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return value; }
                return Json();
            }
            return Json();
        }
        if (c == '"') {
            std::string text;
            if (!StringValue(text)) return Json();
            value.kind = Kind::String;
            value.text = Widen(text);
            return value;
        }
        if (Literal("true")) { value.kind = Kind::Bool; value.flag = true; return value; }
        if (Literal("false")) { value.kind = Kind::Bool; value.flag = false; return value; }
        if (Literal("null")) return value;
        char* end = nullptr;
        double number = std::strtod(s.c_str() + i, &end);
        if (end == s.c_str() + i) return value;
        i = size_t(end - s.c_str());
        value.kind = Kind::Number;
        value.number = number;
        return value;
    }

public:

    Json Value(int depth) {
        Json value;
        Space();
        if (i >= s.size() || depth > 64) return value;
        char c = s[i];
        if (c == '{') {
            ++i;
            value.kind = Kind::Object;
            Space();
            if (i < s.size() && s[i] == '}') { ++i; return value; }
            while (i < s.size()) {
                Space();
                std::string key;
                if (!StringValue(key)) return Json();
                Space();
                if (i >= s.size() || s[i] != ':') return Json();
                ++i;
                value.members[key] = Value(depth + 1);
                Space();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return value; }
                return Json();
            }
            return Json();
        }
        return ParseLiteral(depth, value, c);
    }
};

Json Json::Parse(const std::string& utf8) {
    std::string text = utf8;
    // The C# app writes UTF-8 with or without a byte order mark.
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text.erase(0, 3);
    Parser parser{text};
    return parser.Value(0);
}

namespace {
struct ParsedFile {
    BY_HANDLE_FILE_INFORMATION file{};
    Json value;
};
}

Json Json::ReadAndCacheFile(const std::wstring& path, auto& file, auto& gate, auto& parsed, auto& info, bool& cacheable) {
    if (cacheable) {
        std::lock_guard<std::mutex> lock(gate);
        auto found = parsed.find(path);
        if (found != parsed.end()) {
            const auto& before = found->second.file;
            if (before.dwVolumeSerialNumber == info.dwVolumeSerialNumber &&
                before.nFileIndexLow == info.nFileIndexLow && before.nFileIndexHigh == info.nFileIndexHigh &&
                CompareFileTime(&before.ftLastWriteTime, &info.ftLastWriteTime) == 0 &&
                before.nFileSizeLow == info.nFileSizeLow && before.nFileSizeHigh == info.nFileSizeHigh) {
                CloseHandle(file);
                return found->second.value;
            }
        }
    }
    std::string data;
    char buffer[16384];
    DWORD read = 0;
    bool complete = true;
    for (;;) {
        if (!::ReadFile(file, buffer, sizeof(buffer), &read, nullptr)) {
            complete = false;
            break;
        }
        if (!read)
            break;
        data.append(buffer, read);
    }
    CloseHandle(file);
    if (!complete)
        return Json();
    Json value = Parse(data);
    if (cacheable && !value.IsNull()) {
        std::lock_guard<std::mutex> lock(gate);
        parsed[path] = ParsedFile{info, value};
    }
    return value;
}

Json Json::ReadFile(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return Json();
    // An atomic save swaps in a new file. Its clock tick and size can match the previous version
    // (for example switching between two two-letter language codes), so compare the file identity too.
    static std::mutex gate;
    static std::map<std::wstring, ParsedFile> parsed;
    BY_HANDLE_FILE_INFORMATION info{};
    bool cacheable = path.size() >= 13 && _wcsicmp(path.c_str() + path.size() - 13, L"settings.json") == 0 &&
                     GetFileInformationByHandle(file, &info);
    return ReadAndCacheFile(path, file, gate, parsed, info, cacheable);
}

const Json& Json::operator[](const std::string& key) const {
    static const Json none;
    if (kind != Kind::Object) return none;
    auto found = members.find(key);
    return found == members.end() ? none : found->second;
}

}  // namespace otb

namespace otb {

namespace {

void Quote(std::string& out, const std::string& utf8) {
    const size_t worst = utf8.size() * 6 + 2;
    const size_t base = out.size();
    out.resize(base + worst);
    const size_t written = otb_json_escape_utf8(reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size(),
                                                reinterpret_cast<uint8_t*>(out.data() + base), worst);
    out.resize(written != SIZE_MAX ? base + written : base);
}

}  // namespace

Json Json::Object() {
    Json value;
    value.kind = Kind::Object;
    return value;
}

Json Json::Array() {
    Json value;
    value.kind = Kind::Array;
    return value;
}

Json Json::Of(const std::wstring& text) {
    Json value;
    value.kind = Kind::String;
    value.text = text;
    return value;
}

Json Json::Of(double number) {
    Json value;
    value.kind = Kind::Number;
    value.number = number;
    return value;
}

Json Json::Of(bool flag) {
    Json value;
    value.kind = Kind::Bool;
    value.flag = flag;
    return value;
}

void Json::Set(const std::string& key, Json value) {
    if (kind != Kind::Object) {
        *this = Object();
    }
    members[key] = std::move(value);
}

void Json::Remove(const std::string& key) { members.erase(key); }

void Json::Push(Json value) {
    if (kind != Kind::Array) {
        *this = Array();
    }
    items.push_back(std::move(value));
}

void Json::SerializeInto(std::string& out) const {
    switch (kind) {
    case Kind::Null: out.append("null", 4); break;
    case Kind::Bool:
        if (flag) out.append("true", 4);
        else out.append("false", 5);
        break;
    case Kind::Number: {
        char buf[40];
        int n = (number == double((long long)number) && number > -9e15 && number < 9e15)
                    ? std::snprintf(buf, sizeof(buf), "%lld", (long long)number)
                    : std::snprintf(buf, sizeof(buf), "%.17g", number);
        if (n > 0) out.append(buf, size_t(n));
        break;
    }
    case Kind::String: Quote(out, Narrow(text)); break;
    case Kind::Array:
        out.push_back('[');
        for (size_t i = 0; i < items.size(); ++i) {
            if (i) out.push_back(',');
            items[i].SerializeInto(out);
        }
        out.push_back(']');
        break;
    case Kind::Object: {
        out.push_back('{');
        bool first = true;
        for (const auto& [key, value] : members) {
            if (!first) out.push_back(',');
            first = false;
            Quote(out, key);
            out.push_back(':');
            value.SerializeInto(out);
        }
        out.push_back('}');
        break;
    }
    }
}

std::string Json::Serialize() const {
    std::string out;
    out.reserve(256);
    SerializeInto(out);
    return out;
}

}  // namespace otb
