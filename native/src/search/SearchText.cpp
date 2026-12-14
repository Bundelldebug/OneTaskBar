#include "search/SearchText.h"

#include <algorithm>

#include "core/RustCore.h"

namespace otb {

namespace {

std::wstring CallRustString(size_t (*fn)(const uint16_t*, size_t, uint16_t*, size_t), const std::wstring& input) {
    uint16_t stack[256];
    const auto* ptr = reinterpret_cast<const uint16_t*>(input.data());
    size_t len = fn(ptr, input.size(), stack, 256);
    if (len <= 256) {
        return std::wstring(reinterpret_cast<const wchar_t*>(stack), len);
    }
    std::wstring out(len, L'\0');
    fn(ptr, input.size(), reinterpret_cast<uint16_t*>(out.data()), len);
    return out;
}

}  // namespace

std::wstring searchtext::FromEnglishLayout(const std::wstring& text) {
    return CallRustString(otb_search_from_english, text);
}

std::wstring searchtext::ToEnglishLayout(const std::wstring& text) {
    return CallRustString(otb_search_to_english, text);
}

std::vector<std::wstring> searchtext::Variants(const std::wstring& raw) {
    size_t first = raw.find_first_not_of(L" \t");
    size_t last = raw.find_last_not_of(L" \t");
    std::wstring query = first == std::wstring::npos ? L"" : raw.substr(first, last - first + 1);
    std::vector<std::wstring> result{query};
    if (query.size() < 2) {
        return result;
    }
    bool latin = std::any_of(query.begin(), query.end(), [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); });
    bool hangul = std::any_of(query.begin(), query.end(), [](wchar_t c) { return (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x3131 && c <= 0x3163); });
    if (latin && !hangul) {
        std::wstring korean = FromEnglishLayout(query);
        if (korean != query) {
            result.push_back(korean);
        }
    } else if (hangul && !latin) {
        std::wstring english = ToEnglishLayout(query);
        if (english != query) {
            result.push_back(english);
        }
    }
    return result;
}

std::wstring searchtext::Aliases(const std::wstring& name, const std::wstring& identity) {
    uint16_t stack[512];
    const auto* nptr = reinterpret_cast<const uint16_t*>(name.data());
    const auto* iptr = reinterpret_cast<const uint16_t*>(identity.data());
    size_t len = otb_search_aliases(nptr, name.size(), iptr, identity.size(), stack, 512);
    if (len <= 512) {
        return std::wstring(reinterpret_cast<const wchar_t*>(stack), len);
    }
    std::wstring out(len, L'\0');
    otb_search_aliases(nptr, name.size(), iptr, identity.size(), reinterpret_cast<uint16_t*>(out.data()), len);
    return out;
}

std::wstring searchtext::Fold(const std::wstring& text) {
    return CallRustString(otb_search_fold, text);
}

std::wstring searchtext::Initials(const std::wstring& text) {
    return CallRustString(otb_search_initials, text);
}

bool searchtext::Matches(const std::wstring& text, const std::wstring& query) {
    return otb_search_matches(reinterpret_cast<const uint16_t*>(text.data()), text.size(),
                              reinterpret_cast<const uint16_t*>(query.data()), query.size()) != 0;
}

}  // namespace otb
