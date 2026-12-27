#pragma once
#include <string>

namespace otb::search {

// Questions the search answers itself, on a card above the results. Read and answered in Rust
// (native/rust/otb_core/src/answers.rs).
//   sums:   "12*3+4", "(2+3)^2", "240 x 1.1", "18% of 240", "240의 18%", "240 + 10%"
//   units:  "10km", "5 ft to cm", "72°F", "30평", "16gb to mb" (into the other system when no unit is asked for)
//   timer:  "타이머 10분", "10분 타이머", "타이머 1시간 30분", "timer 10 min", "timer 90s", "timer 5m"
//   PC:     "잠금", "절전", "화면 끄기", "휴지통", "휴지통 비우기" (the whole question only)
//   reminder: "할 일 우유 사기", "리마인더 내일 회의", "todo buy milk"
//   colour:  "#1F7558", "#fff", "rgb(31, 117, 88)", "rgb 31 117 88"
//   password: "비밀번호 16", "random password", "password 20"
//   address: "내 ip", "my ip"
//   qr:     "qr https://example.com", "큐알 안녕하세요"
//   power:  "30분 뒤 종료", "오후 11시에 절전", "종료 취소"
//   money:  "100달러", "5000엔 원으로", "환율 유로"
//   pick:   "글자 추출", "색 추출" (off the screen), "화면 고정", "화면 자"
//   snippet: "상용구 주소 = 서울시 …", then "주소"; "상용구 이름" keeps what was copied; "상용구 삭제 주소"
//   web:    "유튜브 고양이", "지도 강남역", "번역 hello"
//   chance: "주사위", "동전", "뽑기 치킨, 피자", "랜덤 1-100", "로또"
//   layout: "창 배치 저장", "창 배치 복원 업무"
//   close:  "크롬 닫기"
//   ping:   "핑 google.com"
//   focus:  "집중", "집중 25", "focus 50"
struct Command {
    enum Type { None, Sum, Timer, Focus, Pc, Date, Reminder, Colour, Password, Address, Qr, Power, Web, Chance, Money, Layout, Snippet, Port, Text, Heavy, State, Close, Ping };
    enum Task { Lock, Sleep, ScreenOff, RecycleBin, EmptyBin, PickText, PickColour, PickPiece, PickSize };
    enum SnippetAct { CopySnippet, AddSnippet, AddCopied, RemoveSnippet, ListSnippets };
    int act = 0;          // Power: what to do after `seconds` (none: call it off); Layout: 0 save, 1 restore; Snippet: a SnippetAct
    Type type = None;
    double value = 0;     // Sum: the result
    bool unit = false;    // Sum: a conversion; Money: the rates are on their way; Heavy and Ping: being measured
    Task task = Lock;     // Pc: what to do
    double seconds = 0;   // Timer / Focus: the length
    int colour = -1;      // Colour: 0xRRGGBB
    std::wstring copy;    // Date, Colour and Address: what Enter copies; Qr: its text; Reminder: its title; Web: the page; Layout: its name; Snippet: its text
    std::wstring due;     // Reminder: YYYY-MM-DD or empty; Snippet: its name
    std::wstring answer;  // what the card shows ("= 43.2", "10분 타이머 시작")
};

Command ParseCommand(const std::wstring& query);
// Keeps where the windows are, or puts them back.
void RunLayout(const Command& command);
// Keeps a snippet or removes one.
bool RunSnippet(const Command& command);
// Example `index` in the user's language, shown while nothing is typed; empty past the last one.
std::wstring Example(size_t index);
// The number as the card shows it: up to 10 significant digits, grouped thousands, no trailing zeros.
std::wstring FormatNumber(double value);
bool CheckCommands(std::string& report);

}  // namespace otb::search
