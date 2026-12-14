#pragma once
#include <string>

namespace otb::search {

// Oriel's search commands (tryoriel.app "Answers in the search"): a question that is a sum, a timer or a focus session
// gets an answer card above the results.
//   sums:   "12*3+4", "(2+3)^2", "240 x 1.1", "18% of 240", "240의 18%", "240 + 10%"
//   timer:  "타이머 10분", "10분 타이머", "타이머 1시간 30분", "timer 10 min", "timer 90s", "timer 5m"
//   focus:  "집중", "집중 25", "focus 50"
struct Command {
    enum Type { None, Sum, Timer, Focus };
    Type type = None;
    double value = 0;     // Sum: the result
    double seconds = 0;   // Timer / Focus: the length
    std::wstring answer;  // what the card shows ("= 43.2", "10분 타이머 시작")
};

Command ParseCommand(const std::wstring& query);
// The number as the card shows it: up to 10 significant digits, grouped thousands, no trailing zeros.
std::wstring FormatNumber(double value);
bool CheckCommands(std::string& report);

}  // namespace otb::search
