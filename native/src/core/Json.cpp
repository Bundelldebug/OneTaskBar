#include "core/Json.h"

#include <windows.h>

#include <cstdio>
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
};

Json Json::Parse(const std::string& utf8) {
    std::string text = utf8;
    // The C# app writes UTF-8 with or without a byte order mark.
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text.erase(0, 3);
    Parser parser{text};
    return parser.Value(0);
}

Json Json::ReadFile(const std::wstring& path) {
    FILE* file = _wfopen(path.c_str(), L"rb");
    if (!file) return Json();
    std::string data;
    char buffer[16384];
    size_t read;
    while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0) data.append(buffer, read);
    std::fclose(file);
    return Parse(data);
}

const Json& Json::operator[](const std::string& key) const {
    static const Json none;
    if (kind != Kind::Object) return none;
    auto found = members.find(key);
    return found == members.end() ? none : found->second;
}

}  // namespace otb
