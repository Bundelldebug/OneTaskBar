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
    const std::map<std::string, Json>& Members() const { return members; }
    // A member of an object, or a shared Null.
    const Json& operator[](const std::string& key) const;

    // Building and changing values (the native app writes the C# data files only while the C# app is not running; see
    // shell/DataStore).
    static Json Object();
    static Json Array();
    static Json Of(const std::wstring& text);
    static Json Of(double number);
    static Json Of(bool flag);
    bool Has(const std::string& key) const { return kind == Kind::Object && members.count(key) != 0; }
    void Set(const std::string& key, Json value);
    void Remove(const std::string& key);
    void Push(Json value);
    std::vector<Json>& MutableItems() { return items; }
    Json& MutableMember(const std::string& key) {
        if (kind != Kind::Object) *this = Object();
        return members[key];
    }
    // Compact JSON, UTF-8; numbers keep full precision so values round-trip.
    std::string Serialize() const;

private:
    void SerializeInto(std::string& out) const;
    struct Parser;
    Kind kind = Kind::Null;
    bool flag = false;
    double number = 0;
    std::wstring text;
    std::vector<Json> items;
    std::map<std::string, Json> members;

    static Json ReadAndCacheFile(const std::wstring& path, auto& file, auto& gate, auto& parsed, auto& info,
        bool& cacheable);
};

}  // namespace otb
