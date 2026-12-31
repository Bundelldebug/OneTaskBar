#include "ui/Loc.h"

#include <atomic>

#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/Json.h"

namespace otb::loc {

extern const Pair kEnglish[], kJapanese[], kChinese[];
extern const size_t kEnglishCount, kJapaneseCount, kChineseCount;
extern const Word kNative[];
extern const size_t kNativeCount;

namespace {

enum class Language { Korean, English, Japanese, Chinese };

std::mutex gate;
Language language = Language::Korean;
std::atomic<int> which{0};
std::unordered_map<std::wstring, std::wstring> table, cache;
std::vector<const std::wstring*> pieces;  // longest first

bool HasHangul(const std::wstring& text) {
    for (wchar_t c : text)
        if (c >= 0xAC00 && c <= 0xD7A3) return true;
    return false;
}

size_t Trimmed(const std::wstring& text) {
    size_t from = text.find_first_not_of(L" \t\n"), to = text.find_last_not_of(L" \t\n");
    return from == std::wstring::npos ? 0 : to - from + 1;
}

void LoadLocked(Language next) {
    if (next == language) return;
    language = next;
    which = int(next);
    table.clear();
    cache.clear();
    pieces.clear();
    if (next == Language::Korean) return;
    const Pair* pairs = next == Language::Japanese ? kJapanese : next == Language::Chinese ? kChinese : kEnglish;
    size_t count = next == Language::Japanese ? kJapaneseCount : next == Language::Chinese ? kChineseCount : kEnglishCount;
    table.reserve(count);
    for (size_t i = 0; i < count; ++i) table.insert_or_assign(pairs[i].korean, pairs[i].other);
    for (size_t i = 0; i < kNativeCount; ++i)
        table.try_emplace(kNative[i].korean, next == Language::Japanese ? kNative[i].japanese : next == Language::Chinese ? kNative[i].chinese : kNative[i].english);
    // Longer wording first, so a phrase wins over the words inside it. One- and two-letter words only match whole.
    for (const auto& entry : table)
        if (Trimmed(entry.first) >= 3 && HasHangul(entry.first)) pieces.push_back(&entry.first);
    std::stable_sort(pieces.begin(), pieces.end(), [](const std::wstring* a, const std::wstring* b) { return a->size() > b->size(); });
}

void Load(Language next) {
    std::lock_guard<std::mutex> lock(gate);
    LoadLocked(next);
}

static void JoinTimeUnits(const std::wstring& korean, std::wstring& result, bool& any, size_t& at, bool& counter) {
    for (const wchar_t* unit : {L"시간", L"분", L"개"}) {
        size_t length = wcslen(unit);
        if (korean.compare(at, length, unit) != 0)
            continue;
        size_t end = at + length;
        if (end < korean.size() && korean[end] >= 0xAC00 && korean[end] <= 0xD7A3)
            continue;
        auto translated = table.find(unit);
        if (translated == table.end())
            continue;
        result += translated->second;
        at = end;
        counter = any = true;
        break;
    }
}

// Text built from several known pieces; pieces that are not known stay as they are.
std::wstring Join(const std::wstring& korean) {
    std::wstring result;
    bool any = false;
    size_t at = 0;
    while (at < korean.size()) {
        const std::wstring* found = nullptr;
        for (const std::wstring* key : pieces)
            if (korean.compare(at, key->size(), *key) == 0) {
                found = key;
                break;
            }
        if (!found) {
            // Short counters match only after a number. Translating arbitrary short syllables would damage names.
            bool counter = false;
            if (at > 0 && korean[at - 1] >= L'0' && korean[at - 1] <= L'9') {
                JoinTimeUnits(korean, result, any, at, counter);
            }
            if (counter)
                continue;
            result += korean[at++];
            continue;
        }
        result += table[*found];
        at += found->size();
        any = true;
    }
    return any ? result : korean;
}

const wchar_t* Name() {
    switch (language) {
    case Language::English: return L"en-US";
    case Language::Japanese: return L"ja-JP";
    case Language::Chinese: return L"zh-CN";
    default: return L"ko-KR";
    }
}

void Replace(std::wstring& text, const std::wstring& from, const std::wstring& to) {
    for (size_t at = text.find(from); at != std::wstring::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
}

}  // namespace

void Reload(const Json& settings) {
    std::wstring choice = settings["Language"].String(L"auto");
    if (choice != L"ko" && choice != L"en" && choice != L"ja" && choice != L"zh") {
        switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_KOREAN: choice = L"ko"; break;
        case LANG_JAPANESE: choice = L"ja"; break;
        case LANG_CHINESE: choice = L"zh"; break;
        default: choice = L"en";
        }
    }
    Load(choice == L"en" ? Language::English : choice == L"ja" ? Language::Japanese : choice == L"zh" ? Language::Chinese : Language::Korean);
}

bool Korean() { return which.load() == 0; }
int Which() { return which.load(); }

const std::wstring& T(const std::wstring& korean) {
    std::lock_guard<std::mutex> lock(gate);
    if (language == Language::Korean || korean.empty()) return korean;
    auto whole = table.find(korean);
    if (whole != table.end()) return whole->second;
    auto known = cache.find(korean);
    if (known != cache.end()) return known->second;
    if (!HasHangul(korean)) return korean;
    // Evict one entry instead of clearing the whole map so references returned earlier in the same expression stay valid.
    if (cache.size() >= 4096) cache.erase(cache.begin());
    return cache.emplace(korean, Join(korean)).first->second;
}

std::wstring Copy(const std::wstring& korean) {
    std::lock_guard<std::mutex> lock(gate);
    if (language == Language::Korean || korean.empty()) return korean;
    auto whole = table.find(korean);
    if (whole != table.end()) return whole->second;
    auto known = cache.find(korean);
    if (known != cache.end()) return known->second;
    if (!HasHangul(korean)) return korean;
    return Join(korean);
}

std::wstring Fill(const std::wstring& korean, std::initializer_list<std::wstring> values) {
    std::wstring text = korean;
    if (const int chosen = Which()) {
        const auto end = kNative + kNativeCount;
        const auto word = std::find_if(kNative, end, [&](const Word& entry) { return korean == entry.korean; });
        if (word != end) text = chosen == 1 ? word->english : chosen == 2 ? word->japanese : word->chinese;
    }
    const std::wstring slot = L"{}";
    size_t at = 0;
    for (const auto& value : values) {
        at = text.find(slot, at);
        if (at == std::wstring::npos) break;
        text.replace(at, slot.size(), value);
        at += value.size();
    }
    return text;
}

std::wstring Date(const SYSTEMTIME& day, const std::wstring& koreanFormat) {
    std::lock_guard<std::mutex> lock(gate);
    std::wstring format = koreanFormat;
    if (language == Language::English) {
        if (format == L"M월 d일 dddd") format = L"dddd, MMMM d";
        else if (format == L"yyyy년 M월 d일 dddd") format = L"dddd, MMMM d, yyyy";
        else {
            Replace(format, L"yyyy년 M월 d일", L"MMMM d, yyyy");
            Replace(format, L"yyyy년 M월", L"MMMM yyyy");
            Replace(format, L"M월 d일", L"MMM d");
            if (format == L"M월") format = L"MMMM";
            if (format == L"yyyy년") format = L"yyyy";
        }
    } else if (language != Language::Korean) {
        // The date letters only: the weekday's own name comes from the locale.
        Replace(format, L"년", L"年");
        Replace(format, L"월", L"月");
        Replace(format, L"일", L"日");
    }
    wchar_t text[96] = {};
    GetDateFormatEx(Name(), 0, &day, format.c_str(), text, ARRAYSIZE(text), nullptr);
    return text;
}

const wchar_t* Locale() {
    std::lock_guard<std::mutex> lock(gate);
    return language == Language::Korean ? LOCALE_NAME_USER_DEFAULT : Name();
}

std::wstring Samples(bool* passed) {
    std::lock_guard<std::mutex> lock(gate);
    const Language before = language;
    SYSTEMTIME day{2026, 11, 1, 30, 9, 5};
    std::wstring result;
    bool ok = true;
    auto lookup = [](const std::wstring& korean) -> std::wstring {
        if (language == Language::Korean || korean.empty()) return korean;
        auto whole = table.find(korean);
        if (whole != table.end()) return whole->second;
        auto known = cache.find(korean);
        if (known != cache.end()) return known->second;
        if (!HasHangul(korean)) return korean;
        return cache.emplace(korean, Join(korean)).first->second;
    };
    for (Language next : {Language::Korean, Language::English, Language::Japanese, Language::Chinese}) {
        LoadLocked(next);
        result += std::wstring(L"[") + Name() + L"] ";
        for (const wchar_t* text : {L"설정", L"빠른 설정", L"알림 지우기", L"일", L"최근 열람", L"Wi-Fi 끄기", L"삼성 브라우저", L"숨긴 앱 3개", L"+9시간"}) result += lookup(text) + L" | ";
        for (const wchar_t* format : {L"M월 d일 dddd", L"M월 d일\ndddd", L"dddd,\nM월 d일", L"yyyy년 M월", L"M월", L"M월 d일"}) {
            std::wstring f = format;
            if (language == Language::English) {
                if (f == L"M월 d일 dddd") f = L"dddd, MMMM d";
                else if (f == L"yyyy년 M월 d일 dddd") f = L"dddd, MMMM d, yyyy";
                else {
                    Replace(f, L"yyyy년 M월 d일", L"MMMM d, yyyy");
                    Replace(f, L"yyyy년 M월", L"MMMM yyyy");
                    Replace(f, L"M월 d일", L"MMM d");
                    if (f == L"M월") f = L"MMMM";
                    if (f == L"yyyy년") f = L"yyyy";
                }
            } else if (language != Language::Korean) {
                Replace(f, L"년", L"年");
                Replace(f, L"월", L"月");
                Replace(f, L"일", L"日");
            }
            wchar_t text[96] = {};
            GetDateFormatEx(Name(), 0, &day, f.c_str(), text, ARRAYSIZE(text), nullptr);
            result += std::wstring(text) + L" | ";
        }
        if (next != Language::Korean) {
            const wchar_t* offset = next == Language::English ? L"+9h" : next == Language::Japanese ? L"+9時間" : L"+9小时";
            ok = lookup(L"+9시간") == offset && !HasHangul(lookup(L"숨긴 앱 3개")) && ok;
            ok = lookup(L"3개발") == L"3개발" && ok;
            ok = !HasHangul(Fill(L"주간 · {}회 · {}", {L"3", L"9K"})) && Fill(L"{} 외 {}개", {L"A{}", L"2"}).find(L"A{}") != std::wstring::npos && ok;
            // Every entry is translated and keeps its places for values.
            for (size_t i = 0; i < kNativeCount; ++i) {
                const std::wstring entry = kNative[i].korean, other = Fill(entry);
                const auto slots = [](const std::wstring& words) {
                    int count = 0;
                    for (size_t at = words.find(L"{}"); at != std::wstring::npos; at = words.find(L"{}", at + 2)) ++count;
                    return count;
                };
                // A lone counter may have no word in the other language.
                if ((!other.empty() || entry.size() == 1) && slots(entry) == slots(other)) continue;
                result += L"incomplete: " + entry + L" | ";
                ok = false;
            }
        }
        result += L"\n";
    }
    LoadLocked(before);
    if (passed)
        *passed = ok;
    return result;
}

}  // namespace otb::loc
