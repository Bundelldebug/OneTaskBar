#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace otb {

// A small JSON reader for the C# app's data files (dock-pins.json, settings.json, ...). Strings are returned as
// UTF-16 for Win32. Numbers are doubles. Unknown or malformed input yields Null values rather than exceptions.
class Json {
public:
    enum class Kind { Null, Bool, Number, String, Array, Object };

    static Json Parse(const std::string& utf8);
    static Json ReadFile(const std::wstring& path);

    Kind Type() const { return kind; }
    bool IsNull() const { return kind == Kind::Null; }
    bool Bool(bool fallback = false) const { return kind == Kind::Bool ? flag : fallback; }
    double Number(double fallback = 0) const { return kind == Kind::Number ? number : fallback; }
    std::wstring String(const std::wstring& fallback = L"") const { return kind == Kind::String ? text : fallback; }
    const std::vector<Json>& Items() const { return items; }
    // A member of an object, or a shared Null.
    const Json& operator[](const std::string& key) const;

private:
    struct Parser;
    Kind kind = Kind::Null;
    bool flag = false;
    double number = 0;
    std::wstring text;
    std::vector<Json> items;
    std::map<std::string, Json> members;
};

}  // namespace otb
