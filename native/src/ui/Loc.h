#pragma once
#include <windows.h>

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
// The wording for the current language; valid until the next call.
const std::wstring& T(const std::wstring& korean);
// A date written the way the language writes it; `koreanFormat` is a Windows date picture as the Korean text has it.
std::wstring Date(const SYSTEMTIME& day, const std::wstring& koreanFormat);
// The locale for times: the user's own in Korean, the language's otherwise.
const wchar_t* Locale();
// --loc-test: sample wording and dates in every language, one per line (no window).
std::wstring Samples(bool* passed = nullptr);

}  // namespace loc

}  // namespace otb
