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
//   focus:  "집중", "집중 25", "focus 50"
struct Command {
    enum Type { None, Sum, Timer, Focus, Pc, Date, Reminder, Colour, Password, Address, Qr };
    enum Task { Lock, Sleep, ScreenOff, RecycleBin, EmptyBin };
    Type type = None;
    double value = 0;     // Sum: the result
    bool unit = false;    // Sum: a conversion
    Task task = Lock;     // Pc: what to do
    double seconds = 0;   // Timer / Focus: the length
    int colour = -1;      // Colour: 0xRRGGBB
    std::wstring copy;    // Date, Colour and Address: what Enter copies; Qr: its text; Reminder: its title
    std::wstring due;     // Reminder: YYYY-MM-DD or empty
    std::wstring answer;  // what the card shows ("= 43.2", "10분 타이머 시작")
};

Command ParseCommand(const std::wstring& query);
// Example `index` in the user's language, shown while nothing is typed; empty past the last one.
std::wstring Example(size_t index);
// The number as the card shows it: up to 10 significant digits, grouped thousands, no trailing zeros.
std::wstring FormatNumber(double value);
bool CheckCommands(std::string& report);

}  // namespace otb::search
