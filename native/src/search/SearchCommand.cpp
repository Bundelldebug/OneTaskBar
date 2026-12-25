#include "search/SearchCommand.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Log.h"
#include "core/RustFeatures.h"

namespace otb::search {

static std::wstring SnippetFile() { return DataFolder() + L"\\snippets.json"; }

static std::wstring LayoutFile() { return DataFolder() + L"\\window-layouts.json"; }

Command ParseCommand(const std::wstring& query) {
    // A name the user gave comes before the app's own words.
    const auto snippets = SnippetFile();
    OtbAnswer made = otb_snippet_answer(snippets.data(), snippets.size(), query.data(), query.size(), rust::Lang());
    if (!made.kind) made = otb_answer(query.data(), query.size(), rust::Lang());
    Command command;
    command.type = Command::Type(made.kind);
    command.unit = made.conversion != 0;
    command.task = Command::Task(made.task);
    command.act = made.task;
    command.colour = made.colour;
    command.value = made.value;
    command.seconds = made.seconds;
    command.copy = rust::Take(made.copy);
    command.due = rust::Take(made.due);
    command.answer = rust::Take(made.words);
    if (command.type == Command::Layout) {
        const auto file = LayoutFile();
        command.answer = rust::Take(otb_layout_words(file.data(), file.size(), command.copy.data(), command.copy.size(), command.act, rust::Lang()));
    }
    return command;
}

bool RunSnippet(const Command& command) {
    const auto file = SnippetFile();
    const bool done = command.act == Command::RemoveSnippet ? otb_snippet_remove(file.data(), file.size(), command.due.data(), command.due.size())
                                                            : otb_snippet_keep(file.data(), file.size(), command.due.data(), command.due.size(), command.copy.data(), command.copy.size());
    Log("search", done ? "snippets changed" : "snippet not kept");
    return done;
}

void RunLayout(const Command& command) {
    const auto file = LayoutFile();
    if (command.act) otb_layout_restore(file.data(), file.size(), command.copy.data(), command.copy.size());
    else Log("search", "window layout: " + std::to_string(otb_layout_save(file.data(), file.size(), command.copy.data(), command.copy.size())) + " windows");
}

std::wstring FormatNumber(double value) { return rust::Take(otb_answer_number(value)); }

std::wstring Example(size_t index) { return rust::Take(otb_answer_example(index, rust::Lang())); }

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
