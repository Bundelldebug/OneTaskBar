#include "system/BudsModel.h"
#include <regex>
#include <cwctype>
#include <cwchar>

namespace otb {
bool IsBudsName(const std::wstring& name) {
    static const std::wregex pattern(L"galaxy\\s*buds|buds\\s*([0-9]|pro|live|fe|plus|core|on|able)|버즈", std::regex::icase);
    return std::regex_search(name, pattern);
}

std::wstring BudsModelName(const std::wstring& name) {
    std::wstring value;
    for (wchar_t letter : name)
        if (!iswspace(letter))
            value += wchar_t(towupper(letter));
    const std::pair<const wchar_t*, const wchar_t*> words[] = {{L"갤럭시", L"GALAXY"}, {L"버즈", L"BUDS"}, {L"프로", L"PRO"},
        {L"코어", L"CORE"}, {L"라이브", L"LIVE"}, {L"플러스", L"PLUS"}, {L"BUDS온", L"BUDSON"}, {L"BUDS에이블", L"BUDSON"}, {L"BUDSABLE", L"BUDSON"}};
    for (const auto& [from, to] : words)
        for (size_t at = value.find(from); at != std::wstring::npos; at = value.find(from))
            value.replace(at, wcslen(from), to);
    const std::pair<const wchar_t*, const wchar_t*> models[] = {{L"BUDS4PRO", L"Buds4Pro"}, {L"BUDS4", L"Buds4"},
        {L"BUDS3FE", L"Buds3FE"}, {L"BUDS3PRO", L"Buds3Pro"}, {L"BUDS3", L"Buds3"}, {L"BUDS2PRO", L"Buds2Pro"},
        {L"BUDS2", L"Buds2"}, {L"BUDSCORE", L"BudsCore"}, {L"BUDSFE", L"BudsFE"}, {L"BUDSLIVE", L"BudsLive"},
        {L"BUDSPRO", L"BudsPro"}, {L"BUDSON", L"BudsOn"}, {L"GALAXYBUDS", L"Buds"}};
    for (const auto& [key, model] : models)
        if (value.find(key) != std::wstring::npos) {
            if (!std::wcscmp(key, L"BUDSON")) {
                static const std::wregex on(L"Buds\\s*(?:On|Able)(?:$|\\s|[()\\[\\]_,.-])|버즈\\s*(?:온|에이블)(?:$|\\s|[()\\[\\]_,.-])", std::regex::icase);
                if (!std::regex_search(name, on))
                    continue;
            }
            return model;
        }
    return {};
}

}  // namespace otb
