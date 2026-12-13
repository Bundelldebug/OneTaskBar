#include "core/Json.h"

#include <windows.h>

#include <cstdio>
#include <map>
#include <mutex>
#include <cstdlib>

#include "core/Log.h"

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
    static void Append(std::string& out, unsigned code) {
        if (code < 0x80) out += char(code);
        else if (code < 0x800) { out += char(0xC0 | code >> 6); out += char(0x80 | (code & 0x3F)); }
        else if (code < 0x10000) { out += char(0xE0 | code >> 12); out += char(0x80 | (code >> 6 & 0x3F)); out += char(0x80 | (code & 0x3F)); }
        else { out += char(0xF0 | code >> 18); out += char(0x80 | (code >> 12 & 0x3F)); out += char(0x80 | (code >> 6 & 0x3F)); out += char(0x80 | (code & 0x3F)); }
    }
    bool StringValue(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) return false;
            char e = s[i++];
            switch (e) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (i + 4 > s.size()) return false;
                unsigned code = std::strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                i += 4;
                // A surrogate pair becomes one code point.
                if (code >= 0xD800 && code < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    unsigned low = std::strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                    if (low >= 0xDC00 && low < 0xE000) {
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                        i += 6;
                    }
                }
                Append(out, code);
                break;
            }
            default: out += e;
            }
        }
        if (i >= s.size()) return false;
        ++i;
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
    out += '"';
    for (unsigned char c : utf8) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20) {
                char code[8];
                std::snprintf(code, sizeof(code), "\\u%04x", c);
                out += code;
            } else {
                out += char(c);
            }
        }
    }
    out += '"';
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

std::string Json::Serialize() const {
    std::string out;
    switch (kind) {
    case Kind::Null: out = "null"; break;
    case Kind::Bool: out = flag ? "true" : "false"; break;
    case Kind::Number: {
        char text[40];
        if (number == double((long long)number) && number > -9e15 && number < 9e15) std::snprintf(text, sizeof(text), "%lld", (long long)number);
        else std::snprintf(text, sizeof(text), "%.17g", number);
        out = text;
        break;
    }
    case Kind::String: Quote(out, Narrow(text)); break;
    case Kind::Array:
        out += '[';
        for (size_t i = 0; i < items.size(); ++i) {
            if (i) out += ',';
            out += items[i].Serialize();
        }
        out += ']';
        break;
    case Kind::Object: {
        out += '{';
        bool first = true;
        for (const auto& [key, value] : members) {
            if (!first) out += ',';
            first = false;
            Quote(out, key);
            out += ':';
            out += value.Serialize();
        }
        out += '}';
        break;
    }
    }
    return out;
}

}  // namespace otb
