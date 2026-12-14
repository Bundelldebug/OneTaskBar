#pragma once
#include <string>
#include <vector>

namespace otb {

// The C# launcher's text matching (LauncherSearch + SearchKorean).
namespace searchtext {

// "qmfkdnwj" -> "브라우저": text typed with the English layout on, turned back into Hangul.
std::wstring FromEnglishLayout(const std::wstring& text);
// "챗" -> "cot": Hangul typed where English was meant, turned back into the keys.
std::wstring ToEnglishLayout(const std::wstring& text);
// What was typed, plus its other-layout reading (two characters or more, one script only).
std::vector<std::wstring> Variants(const std::wstring& query);
// Korean spellings of well-known English app names found in the name or identity ("chatgpt" -> "챗지피티 ...").
std::wstring Aliases(const std::wstring& name, const std::wstring& identity);
// NFKC, lower case, no white space.
std::wstring Fold(const std::wstring& text);
// Fold, with each Hangul syllable replaced by its initial consonant (초성 검색).
std::wstring Initials(const std::wstring& text);
// Every word of some variant of the query is in the text or in its initials.
bool Matches(const std::wstring& text, const std::wstring& query);

}  // namespace searchtext

}  // namespace otb
