#include "search/SearchCommand.h"

#include <cmath>
#include <cstdio>
#include <cwctype>

namespace otb::search {

namespace {

std::wstring Lower(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) out += wchar_t(towlower(c));
    return out;
}

std::wstring Trim(const std::wstring& text) {
    size_t a = text.find_first_not_of(L" \t"), b = text.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : text.substr(a, b - a + 1);
}

// A small calculator: + - * / ^, brackets, unary minus, postfix % (a hundredth; after + or - a share of the left side,
// as a pocket calculator does: 240 + 10% = 264).
class Calc {
public:
    explicit Calc(const std::wstring& text) : s(text) {}
    bool Run(double& out) {
        bool percent = false;
        out = Expr(percent);
        Skip();
        return ok && pos == s.size() && std::isfinite(out);
    }

private:
    const std::wstring& s;
    size_t pos = 0;
    bool ok = true;

    void Skip() {
        while (pos < s.size() && s[pos] == L' ') ++pos;
    }
    bool Eat(wchar_t c) {
        Skip();
        if (pos < s.size() && s[pos] == c) {
            ++pos;
            return true;
        }
        return false;
    }
    double Expr(bool& percent) {
        double value = Term(percent);
        for (;;) {
            Skip();
            if (pos >= s.size() || (s[pos] != L'+' && s[pos] != L'-')) return value;
            const double sign = s[pos++] == L'+' ? 1 : -1;
            bool share = false;
            double right = Term(share);
            value = share ? value + sign * value * right : value + sign * right;
            percent = false;
        }
    }
    double Term(bool& percent) {
        double value = Power(percent);
        for (;;) {
            Skip();
            if (pos >= s.size() || (s[pos] != L'*' && s[pos] != L'/')) return value;
            const bool divide = s[pos++] == L'/';
            bool ignored = false;
            double right = Power(ignored);
            if (divide && right == 0) ok = false;
            value = divide ? (right == 0 ? 0 : value / right) : value * right;
            percent = false;
        }
    }
    double Power(bool& percent) {
        double base = Unary(percent);
        if (Eat(L'^')) {
            bool ignored = false;
            base = std::pow(base, Power(ignored));
            percent = false;
        }
        return base;
    }
    double Unary(bool& percent) {
        if (Eat(L'-')) return -Unary(percent);
        if (Eat(L'+')) return Unary(percent);
        double value = Primary();
        if (Eat(L'%')) {
            value /= 100;
            percent = true;
        }
        return value;
    }
    double Primary() {
        Skip();
        if (Eat(L'(')) {
            bool ignored = false;
            double value = Expr(ignored);
            if (!Eat(L')')) ok = false;
            return value;
        }
        size_t start = pos;
        while (pos < s.size() && (iswdigit(s[pos]) || s[pos] == L'.')) ++pos;
        if (start == pos) {
            ok = false;
            return 0;
        }
        return wcstod(s.substr(start, pos - start).c_str(), nullptr);
    }
};

// Writes the sum in the calculator's own symbols: × x ÷ become * /, thousands commas go, "a% of b" and "b의 a%" become
// a% * b. Empty when the words are not a sum.
std::wstring Normalize(const std::wstring& lower) {
    std::wstring text;
    for (size_t i = 0; i < lower.size(); ++i) {
        wchar_t c = lower[i];
        if (c == L'×' || c == L'·') c = L'*';
        else if (c == L'÷') c = L'/';
        else if (c == L'x' && i > 0 && i + 1 < lower.size()) {
            // "3 x 4" or "3x4": between numbers only.
            size_t a = lower.find_last_not_of(L' ', i - 1), b = lower.find_first_not_of(L' ', i + 1);
            if (a != std::wstring::npos && b != std::wstring::npos && (iswdigit(lower[a]) || lower[a] == L')' || lower[a] == L'%') &&
                (iswdigit(lower[b]) || lower[b] == L'(' || lower[b] == L'.'))
                c = L'*';
        } else if (c == L',' && i > 0 && i + 1 < lower.size() && iswdigit(lower[i - 1]) && iswdigit(lower[i + 1])) {
            continue;  // 1,200
        }
        text += c;
    }
    auto replace = [&](const std::wstring& from, const std::wstring& to) {
        for (size_t at = text.find(from); at != std::wstring::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    };
    // "18% of 240" -> "18% * (240)"
    size_t of = text.find(L"% of ");
    if (of != std::wstring::npos) text = text.substr(0, of + 1) + L"*(" + text.substr(of + 5) + L")";
    // "240의 18%" -> "(240) * 18%"
    size_t ui = text.find(L"의 ");
    if (ui == std::wstring::npos) ui = text.find(L"의");
    if (ui != std::wstring::npos) {
        std::wstring after = Trim(text.substr(ui + 1));
        if (!after.empty() && after.back() == L'%') text = L"(" + text.substr(0, ui) + L")*" + after;
    }
    replace(L"=", L"");
    for (wchar_t c : text)
        if (!(iswdigit(c) || c == L'.' || c == L' ' || c == L'+' || c == L'-' || c == L'*' || c == L'/' || c == L'^' || c == L'%' || c == L'(' || c == L')'))
            return L"";
    return Trim(text);
}

bool IsSum(const std::wstring& text) {
    // A sum has an operator after its first number (a bare "-5" or "42" is not a question to answer).
    bool digit = false;
    for (wchar_t c : text) {
        if (iswdigit(c)) digit = true;
        else if (digit && (c == L'+' || c == L'-' || c == L'*' || c == L'/' || c == L'^' || c == L'%')) return true;
    }
    return false;
}

// "1시간 30분", "90s", "10 min", "5": a length in seconds (a bare number is minutes); -1 when the words are not one.
double Length(const std::wstring& words) {
    double total = 0;
    bool any = false;
    size_t i = 0;
    while (i < words.size()) {
        while (i < words.size() && words[i] == L' ') ++i;
        if (i >= words.size()) break;
        size_t start = i;
        while (i < words.size() && (iswdigit(words[i]) || words[i] == L'.')) ++i;
        if (start == i) return -1;
        double number = wcstod(words.substr(start, i - start).c_str(), nullptr);
        while (i < words.size() && words[i] == L' ') ++i;
        size_t unitStart = i;
        while (i < words.size() && !iswdigit(words[i]) && words[i] != L' ') ++i;
        std::wstring unit = words.substr(unitStart, i - unitStart);
        double scale;
        if (unit.empty() || unit == L"분" || unit == L"m" || unit == L"min" || unit == L"mins" || unit == L"minute" || unit == L"minutes") scale = 60;
        else if (unit == L"시간" || unit == L"h" || unit == L"hr" || unit == L"hrs" || unit == L"hour" || unit == L"hours") scale = 3600;
        else if (unit == L"초" || unit == L"s" || unit == L"sec" || unit == L"secs" || unit == L"second" || unit == L"seconds") scale = 1;
        else return -1;
        total += number * scale;
        any = true;
    }
    return any ? total : -1;
}

// The words without a keyword at either end; false when the keyword is not there.
bool Strip(const std::wstring& text, const std::wstring& keyword, std::wstring& rest) {
    if (text.compare(0, keyword.size(), keyword) == 0) {
        rest = Trim(text.substr(keyword.size()));
        return true;
    }
    if (text.size() >= keyword.size() && text.compare(text.size() - keyword.size(), keyword.size(), keyword) == 0) {
        rest = Trim(text.substr(0, text.size() - keyword.size()));
        return true;
    }
    return false;
}

std::wstring Spoken(double seconds) {
    int s = int(seconds + .5), h = s / 3600, m = s % 3600 / 60, r = s % 60;
    std::wstring out;
    if (h) out += std::to_wstring(h) + L"시간 ";
    if (m) out += std::to_wstring(m) + L"분 ";
    if (r || out.empty()) out += std::to_wstring(r) + L"초 ";
    return Trim(out);
}

}  // namespace

std::wstring FormatNumber(double value) {
    if (std::fabs(value) < 1e-12) value = 0;
    wchar_t buffer[64];
    swprintf(buffer, 64, L"%.10g", value);
    std::wstring text = buffer;
    if (text.find(L'e') != std::wstring::npos) return text;
    // Group the whole part in thousands.
    size_t dot = text.find(L'.');
    size_t end = dot == std::wstring::npos ? text.size() : dot;
    size_t begin = text[0] == L'-' ? 1 : 0;
    for (int at = int(end) - 3; at > int(begin); at -= 3) text.insert(size_t(at), L",");
    return text;
}

Command ParseCommand(const std::wstring& query) {
    Command command;
    const std::wstring text = Trim(Lower(query));
    if (text.empty() || text.size() > 120) return command;
    std::wstring rest;
    // A focus session: "집중", "집중 25", "focus 50 min".
    if (Strip(text, L"집중", rest) || Strip(text, L"focus", rest)) {
        double seconds = rest.empty() ? 25 * 60 : Length(rest);
        if (seconds > 0 && seconds <= 12 * 3600) {
            command.type = Command::Focus;
            command.seconds = seconds;
            command.answer = Spoken(seconds) + L" 집중 시작";
        }
        return command;
    }
    if (Strip(text, L"타이머", rest) || Strip(text, L"timer", rest)) {
        double seconds = Length(rest);
        if (seconds > 0 && seconds <= 24 * 3600) {
            command.type = Command::Timer;
            command.seconds = seconds;
            command.answer = Spoken(seconds) + L" 타이머 시작";
        }
        return command;
    }
    std::wstring sum = Normalize(text);
    if (sum.empty() || !IsSum(sum)) return command;
    double value = 0;
    if (!Calc(sum).Run(value)) return command;
    command.type = Command::Sum;
    command.value = value;
    command.answer = L"= " + FormatNumber(value);
    return command;
}

static bool CheckCommandResult(std::string& report, bool& passed, auto& sum, auto& length, auto& none) {
    sum(L"12*3+4", 40);
    sum(L"(2+3)^2", 25);
    sum(L"2^3^2", 512);
    sum(L"240 x 1.1", 264);
    sum(L"18% of 240", 43.2);
    sum(L"240의 18%", 43.2);
    sum(L"240 + 10%", 264);
    sum(L"240 - 25%", 180);
    sum(L"1,200 / 4", 300);
    sum(L"-3 * -2", 6);
    sum(L"10 ÷ 4", 2.5);
    sum(L"7 × 6 =", 42);
    length(L"타이머 10분", Command::Timer, 600);
    length(L"10분 타이머", Command::Timer, 600);
    length(L"타이머 1시간 30분", Command::Timer, 5400);
    length(L"timer 90s", Command::Timer, 90);
    length(L"Timer 5 min", Command::Timer, 300);
    length(L"집중", Command::Focus, 1500);
    length(L"집중 50", Command::Focus, 3000);
    length(L"focus 45 min", Command::Focus, 2700);
    none(L"42");
    none(L"-5");
    none(L"chrome");
    none(L"1/0");
    none(L"(2+3");
    none(L"타이머");
    none(L"xbox");
    none(L"windows 11");
    report += FormatNumber(1234567.5) == L"1,234,567.5" ? "PASS format\n" : "FAIL format\n";
    passed = passed && FormatNumber(1234567.5) == L"1,234,567.5";
    return passed;
}

bool CheckCommands(std::string& report) {
    bool ok = true;
    auto sum = [&](const wchar_t* q, double expected) {
        Command c = ParseCommand(q);
        bool pass = c.type == Command::Sum && std::fabs(c.value - expected) < 1e-9 * std::max(1.0, std::fabs(expected));
        char line[200];
        snprintf(line, sizeof(line), "%s sum %ls = %.10g\n", pass ? "PASS" : "FAIL", q, c.value);
        report += line;
        ok = ok && pass;
    };
    auto length = [&](const wchar_t* q, Command::Type type, double seconds) {
        Command c = ParseCommand(q);
        bool pass = c.type == type && std::fabs(c.seconds - seconds) < .01;
        char line[200];
        snprintf(line, sizeof(line), "%s length %ls = %d %.0f\n", pass ? "PASS" : "FAIL", q, int(c.type), c.seconds);
        report += line;
        ok = ok && pass;
    };
    auto none = [&](const wchar_t* q) {
        bool pass = ParseCommand(q).type == Command::None;
        char line[200];
        snprintf(line, sizeof(line), "%s none %ls\n", pass ? "PASS" : "FAIL", q);
        report += line;
        ok = ok && pass;
    };
    return CheckCommandResult(report, ok, sum, length, none);
}

}  // namespace otb::search
