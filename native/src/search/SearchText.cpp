#include "search/SearchText.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <sstream>

namespace otb {

namespace {

const std::wstring Cho = L"ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ";
const std::wstring Jung = L"ㅏㅐㅑㅒㅓㅔㅕㅖㅗㅘㅙㅚㅛㅜㅝㅞㅟㅠㅡㅢㅣ";
const std::wstring Jong = L" ㄱㄲㄳㄴㄵㄶㄷㄹㄺㄻㄼㄽㄾㄿㅀㅁㅂㅄㅅㅆㅇㅈㅊㅋㅌㅍㅎ";
const std::wstring Letters = L"qwertyuiopasdfghjklzxcvbnm";
const std::wstring Plain = L"ㅂㅈㄷㄱㅅㅛㅕㅑㅐㅔㅁㄴㅇㄹㅎㅗㅓㅏㅣㅋㅌㅊㅍㅠㅜㅡ";
const std::wstring ShiftLetters = L"qwertop";
const std::wstring ShiftJamo = L"ㅃㅉㄸㄲㅆㅒㅖ";
const wchar_t* vowelPairs[] = {L"ㅗㅏㅘ", L"ㅗㅐㅙ", L"ㅗㅣㅚ", L"ㅜㅓㅝ", L"ㅜㅔㅞ", L"ㅜㅣㅟ", L"ㅡㅣㅢ"};
const wchar_t* endPairs[] = {L"ㄱㅅㄳ", L"ㄴㅈㄵ", L"ㄴㅎㄶ", L"ㄹㄱㄺ", L"ㄹㅁㄻ", L"ㄹㅂㄼ", L"ㄹㅅㄽ", L"ㄹㅌㄾ", L"ㄹㅍㄿ", L"ㄹㅎㅀ", L"ㅂㅅㅄ"};

int IndexOf(const std::wstring& text, wchar_t c) {
    size_t at = text.find(c);
    return at == std::wstring::npos ? -1 : int(at);
}

wchar_t Key(wchar_t letter) {
    wchar_t lower = wchar_t(std::towlower(letter));
    int index = IndexOf(Letters, lower);
    if (index < 0) return 0;
    if (letter != lower) {
        int shifted = IndexOf(ShiftLetters, lower);
        if (shifted >= 0) return ShiftJamo[shifted];
    }
    return Plain[index];
}

template <size_t N>
wchar_t Pair(const wchar_t* (&table)[N], wchar_t first, wchar_t second) {
    for (const wchar_t* entry : table)
        if (entry[0] == first && entry[1] == second) return entry[2];
    return 0;
}

class Composer {
public:
    std::wstring Result() {
        Flush();
        return output;
    }
    void Other(wchar_t value) {
        Flush();
        output += value;
    }
    void Add(wchar_t jamo) {
        int vowel = IndexOf(Jung, jamo);
        if (vowel >= 0) {
            AddVowel(vowel);
            return;
        }
        int start = IndexOf(Cho, jamo);
        if (cho < 0 || jung < 0) {
            Flush();
            cho = start;
            return;
        }
        if (jong == 0) {
            int end = IndexOf(Jong, jamo);
            if (end > 0) {
                jong = end;
                return;
            }
            Flush();
            cho = start;
            return;
        }
        wchar_t joined = Pair(endPairs, Jong[jong], jamo);
        if (joined) {
            jong = IndexOf(Jong, joined);
            return;
        }
        Flush();
        cho = start;
    }

private:
    void Flush() {
        if (cho >= 0 && jung >= 0) output += wchar_t(0xAC00 + (cho * 21 + jung) * 28 + jong);
        else if (cho >= 0) output += Cho[cho];
        else if (jung >= 0) output += Jung[jung];
        cho = jung = -1;
        jong = 0;
    }
    void AddVowel(int vowel) {
        if (cho >= 0 && jung < 0) {
            jung = vowel;
            return;
        }
        if (cho >= 0 && jung >= 0 && jong == 0) {
            wchar_t joined = Pair(vowelPairs, Jung[jung], Jung[vowel]);
            if (joined) {
                jung = IndexOf(Jung, joined);
                return;
            }
        }
        if (cho >= 0 && jung >= 0 && jong > 0) {
            wchar_t last = Jong[jong];
            int carried;
            const wchar_t* split = nullptr;
            for (const wchar_t* entry : endPairs)
                if (entry[2] == last) {
                    split = entry;
                    break;
                }
            if (split) {
                jong = IndexOf(Jong, split[0]);
                carried = IndexOf(Cho, split[1]);
            } else {
                jong = 0;
                carried = IndexOf(Cho, last);
            }
            Flush();
            cho = carried;
            jung = vowel;
            return;
        }
        Flush();
        jung = vowel;
    }

    std::wstring output;
    int cho = -1, jung = -1, jong = 0;
};

void Spell(std::wstring& result, wchar_t jamo) {
    for (const wchar_t* entry : vowelPairs)
        if (entry[2] == jamo) {
            Spell(result, entry[0]);
            Spell(result, entry[1]);
            return;
        }
    for (const wchar_t* entry : endPairs)
        if (entry[2] == jamo) {
            Spell(result, entry[0]);
            Spell(result, entry[1]);
            return;
        }
    int shifted = IndexOf(ShiftJamo, jamo);
    if (shifted >= 0) {
        result += wchar_t(std::towupper(ShiftLetters[shifted]));
        return;
    }
    int index = IndexOf(Plain, jamo);
    if (index >= 0) result += Letters[index];
}

const wchar_t* names[][2] = {
    {L"chatgpt", L"챗지피티 챗GPT 챗쥐피티 지피티"}, {L"codex", L"코덱스"}, {L"claude", L"클로드"}, {L"chrome", L"크롬 구글크롬"},
    {L"edge", L"엣지 마이크로소프트엣지"}, {L"firefox", L"파이어폭스 파폭"}, {L"whale", L"웨일 네이버웨일"}, {L"opera", L"오페라"},
    {L"brave", L"브레이브"}, {L"samsung internet", L"삼성인터넷 삼성브라우저"}, {L"steam", L"스팀"}, {L"epicgames", L"에픽게임즈 에픽"},
    {L"discord", L"디스코드 디코"}, {L"spotify", L"스포티파이 스포티"}, {L"telegram", L"텔레그램 텔레"}, {L"slack", L"슬랙"},
    {L"zoom", L"줌"}, {L"teams", L"팀즈 팀스"}, {L"line", L"라인"}, {L"kakaotalk", L"카카오톡 카톡"}, {L"notion", L"노션"},
    {L"obsidian", L"옵시디언"}, {L"figma", L"피그마"}, {L"obs", L"오비에스 방송"}, {L"vlc", L"브이엘씨"}, {L"potplayer", L"팟플레이어"},
    {L"youtube", L"유튜브"}, {L"netflix", L"넷플릭스"}, {L"github", L"깃허브 깃헙"},
    {L"visual studio code", L"비주얼스튜디오코드 브이에스코드 비쥬얼스튜디오"}, {L"visual studio", L"비주얼스튜디오 비쥬얼스튜디오"},
    {L"vscode", L"브이에스코드 비주얼스튜디오코드"}, {L"powershell", L"파워쉘 파워셸 파워쉘"}, {L"terminal", L"터미널 명령 프롬프트"},
    {L"word", L"워드"}, {L"excel", L"엑셀"}, {L"powerpoint", L"파워포인트 피피티"}, {L"onenote", L"원노트"}, {L"outlook", L"아웃룩"},
    {L"photoshop", L"포토샵 포샵"}, {L"illustrator", L"일러스트레이터 일러스트"}, {L"premiere", L"프리미어"}, {L"lightroom", L"라이트룸"},
    {L"minecraft", L"마인크래프트 마크"}, {L"league of legends", L"리그오브레전드 롤"}, {L"riot", L"라이엇"}, {L"battle.net", L"배틀넷"},
    {L"valorant", L"발로란트 발로"}, {L"overwatch", L"오버워치"}, {L"paint", L"그림판"}, {L"notepad", L"메모장"}, {L"calculator", L"계산기"},
    {L"explorer", L"탐색기 파일"}, {L"settings", L"설정"}, {L"store", L"스토어 마이크로소프트스토어"}, {L"whatsapp", L"왓츠앱 왓츠앱"},
    {L"instagram", L"인스타그램 인스타"}, {L"twitter", L"트위터"}, {L"facebook", L"페이스북"}, {L"tiktok", L"틱톡"}, {L"twitch", L"트위치"},
    {L"dropbox", L"드롭박스"}, {L"onedrive", L"원드라이브"}, {L"google drive", L"구글드라이브"}, {L"adobe", L"어도비"},
    {L"autocad", L"오토캐드"}, {L"blender", L"블렌더"}, {L"unity", L"유니티"}, {L"docker", L"도커"}, {L"python", L"파이썬"}, {L"java", L"자바"},
    {L"zip", L"압축 알집"}, {L"winrar", L"윈라르 압축"}, {L"7-zip", L"세븐집 압축"}, {L"bandizip", L"반디집 압축"}, {L"everything", L"에브리씽"},
};

// Lower-case letters and digits only, split into words, so "word" does not match "keyword".
std::wstring Words(const std::wstring& text) {
    std::wstring spaced;
    for (wchar_t c : text) spaced += std::iswalnum(c) ? wchar_t(std::towlower(c)) : L' ';
    std::wstringstream stream(spaced);
    std::wstring word, result;
    while (stream >> word) result += (result.empty() ? L"" : L" ") + word;
    return result;
}

std::vector<std::wstring> Split(const std::wstring& text) {
    std::vector<std::wstring> words;
    std::wstringstream stream(text);
    std::wstring word;
    while (stream >> word) words.push_back(word);
    return words;
}

}  // namespace

std::wstring searchtext::FromEnglishLayout(const std::wstring& text) {
    Composer composer;
    for (wchar_t letter : text) {
        wchar_t jamo = Key(letter);
        if (!jamo) composer.Other(letter);
        else composer.Add(jamo);
    }
    return composer.Result();
}

std::wstring searchtext::ToEnglishLayout(const std::wstring& text) {
    std::wstring result;
    for (wchar_t value : text) {
        if (value >= 0xAC00 && value <= 0xD7A3) {
            int index = value - 0xAC00;
            Spell(result, Cho[index / 588]);
            Spell(result, Jung[index % 588 / 28]);
            int end = index % 28;
            if (end > 0) Spell(result, Jong[end]);
        } else if (value >= 0x3131 && value <= 0x3163) {
            Spell(result, value);
        } else {
            result += value;
        }
    }
    return result;
}

std::vector<std::wstring> searchtext::Variants(const std::wstring& raw) {
    size_t first = raw.find_first_not_of(L" \t"), last = raw.find_last_not_of(L" \t");
    std::wstring query = first == std::wstring::npos ? L"" : raw.substr(first, last - first + 1);
    std::vector<std::wstring> result{query};
    if (query.size() < 2) return result;
    bool latin = std::any_of(query.begin(), query.end(), [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); });
    bool hangul = std::any_of(query.begin(), query.end(), [](wchar_t c) { return (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x3131 && c <= 0x3163); });
    if (latin && !hangul) {
        std::wstring korean = FromEnglishLayout(query);
        if (korean != query) result.push_back(korean);
    } else if (hangul && !latin) {
        std::wstring english = ToEnglishLayout(query);
        if (english != query) result.push_back(english);
    }
    return result;
}

std::wstring searchtext::Aliases(const std::wstring& name, const std::wstring& identity) {
    std::wstring haystack = L" " + Words(name + L" " + identity) + L" ";
    std::wstring extra;
    for (const auto& entry : names)
        if (haystack.find(L" " + Words(entry[0]) + L" ") != std::wstring::npos) extra += std::wstring(L" ") + entry[1];
    return extra;
}

std::wstring searchtext::Fold(const std::wstring& text) {
    std::wstring normal = text;
    int size = NormalizeString(NormalizationKC, text.c_str(), int(text.size()), nullptr, 0);
    if (size > 0) {
        normal.resize(size);
        size = NormalizeString(NormalizationKC, text.c_str(), int(text.size()), normal.data(), size);
        normal.resize(size > 0 ? size : 0);
        if (size <= 0) normal = text;
    }
    std::wstring result;
    for (wchar_t c : normal)
        if (!std::iswspace(c)) result += wchar_t(std::towlower(c));
    return result;
}

std::wstring searchtext::Initials(const std::wstring& text) {
    std::wstring result;
    for (wchar_t c : Fold(text)) result += (c >= 0xAC00 && c <= 0xD7A3) ? wchar_t(0x1100 + (c - 0xAC00) / 588) : c;
    return result;
}

bool searchtext::Matches(const std::wstring& text, const std::wstring& query) {
    std::wstring normal = Fold(text), heads = Initials(text);
    for (const auto& variant : Variants(query)) {
        auto words = Split(variant);
        if (words.empty()) continue;
        bool all = std::all_of(words.begin(), words.end(), [&](const std::wstring& word) {
            std::wstring folded = Fold(word);
            return normal.find(folded) != std::wstring::npos || heads.find(folded) != std::wstring::npos;
        });
        if (all) return true;
    }
    return false;
}

}  // namespace otb
