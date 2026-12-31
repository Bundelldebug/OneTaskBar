#pragma once
#include <string>

namespace otb {

// --features-test: the dock's shortcuts, the search's answers, the clipboard, the calendar, the stash, the previews,
// Alt+Tab, the menu keys and the backup, on windows and data of its own (pictures in the report folder, no input sent).
struct FeatureChecks {
    static bool Run(std::string& report);

private:
    static void Answers(auto& check, auto& capture);
    static void Picks(auto& check, auto& capture);
    static void Plans(auto& check, auto& capture);
    static void Clipboard(auto& check, auto& capture);
    static void Calendar(auto& check, auto& capture);
    // The words of a panel over a white window (`ground` is what lies under it).
    static void Readable(auto& check, auto& capture, auto& ground);
    static void Stash(auto& check, auto& capture);
    static void Windows(auto& check, auto& capture);
    static void Bar(auto& check, auto& capture);
    static void EndTask(auto& check, auto& dock);
    static void Power(auto& check, auto& capture);
    static void Backup(auto& check);
};

}  // namespace otb
