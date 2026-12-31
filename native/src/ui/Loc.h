#pragma once
#include <windows.h>

#include <initializer_list>
#include <string>

namespace otb {

class Json;

// C# Loc: the interface is written in Korean. Another language (the Language setting; "auto" follows Windows) is
// applied where text reaches the screen: the whole wording is looked up, then known pieces of three letters or more,
// longest first. Wording not in a table (names, numbers, rare messages) stays as written.
namespace loc {

struct Pair {
    const wchar_t* korean;
    const wchar_t* other;
};
// Wording only the native app has (LocNative.cpp).
struct Word {
    const wchar_t *korean, *english, *japanese, *chinese;
};

// Reads the Language setting; style::Reload calls it.
void Reload(const Json& settings);
bool Korean();
// 0 Korean, 1 English, 2 Japanese, 3 Chinese — safe to read from any thread (the live sources' worker
// writes its words in the language as it goes); Say picks one of the four.
int Which();
inline const wchar_t* Say(const wchar_t* korean, const wchar_t* english, const wchar_t* japanese, const wchar_t* chinese) {
    switch (Which()) {
    case 1: return english;
    case 2: return japanese;
    case 3: return chinese;
    default: return korean;
    }
}
// The wording for the current language; valid until the next call.
const std::wstring& T(const std::wstring& korean);
// Thread-safe lookup returning by value (safe to call from worker threads).
std::wstring Copy(const std::wstring& korean);
// Wording from the table with its {} filled in order. Safe on any thread, unlike T.
std::wstring Fill(const std::wstring& korean, std::initializer_list<std::wstring> values = {});
// A date written the way the language writes it; `koreanFormat` is a Windows date picture as the Korean text has it.
std::wstring Date(const SYSTEMTIME& day, const std::wstring& koreanFormat);
// The locale for times: the user's own in Korean, the language's otherwise.
const wchar_t* Locale();
// --loc-test: sample wording and dates in every language, one per line (no window).
std::wstring Samples(bool* passed = nullptr);

}  // namespace loc

}  // namespace otb
