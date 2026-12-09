#include "custom/AssistantPolicy.h"
#include <iostream>

using namespace otb::custom::assistant_policy;
int main() {
    int count = 0;
    int failed = 0;
    auto check = [&](bool value, const char* name) {
        ++count;
        if (!value) { ++failed; std::cerr << "FAIL " << name << '\n'; }
    };
    check(Identify(L"strata-desktop.exe", L"") == Desktop::Strata, "Strata executable");
    check(Identify(L"lm studio.exe", L"") == Desktop::LMStudio, "LM Studio executable");
    check(Identify(L"opencode.exe", L"") == Desktop::OpenCode, "OpenCode executable");
    check(Identify(L"", L"ai.strata.desktop") == Desktop::Strata, "Strata desktop AppID");
    check(Identify(L"", L"ai.elementlabs.lmstudio") == Desktop::LMStudio, "LM Studio desktop AppID");
    check(Identify(L"", L"ai.opencode.desktop") == Desktop::OpenCode, "OpenCode desktop AppID");
    check(Identify(L"windowsterminal.exe", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App") == Desktop::None, "not every terminal");
    check(Identify(L"opencode-cli.exe", L"") == Desktop::None, "not background CLI process");
    check(Identify(L"other.exe", L"ai.opencode.desktop.preview") == Desktop::None, "reject misleading AppID");
    check(Working(Desktop::Strata, L"stop task", L"", L"", true, false), "Strata running");
    check(Working(Desktop::Strata, L"stop", L"", L"", true, ComposerMarker(L"composer-stop")), "Strata active chat");
    check(!Working(Desktop::Strata, L"stop", L"", L"", true, false), "Strata generic engine stop rejected");
    check(Working(Desktop::Strata, L"작업 중지", L"", L"", true, false), "Strata Korean stop");
    check(Working(Desktop::Strata, L"", L"", L"stop the assistant now", true, false), "Strata tooltip");
    check(!Working(Desktop::Strata, L"cancel download", L"", L"", true, false), "Strata download is not inference");
    check(!Working(Desktop::Strata, L"cancel request", L"", L"", true, false), "Strata queued server request is not a turn");
    check(Working(Desktop::LMStudio, L"stop generating", L"", L"", true, false), "LM Studio generating");
    check(!Working(Desktop::LMStudio, L"stop server", L"", L"", true, false), "LM Studio server alone is not busy");
    check(!Working(Desktop::LMStudio, L"send", L"", L"", true, false), "LM Studio idle composer");
    check(!Working(Desktop::LMStudio, L"stop generating", L"", L"", false, false), "disabled stop is not a turn");
    check(Working(Desktop::OpenCode, L"stop", L"", L"", true, ComposerMarker(L"group/composer relative w-full")), "OpenCode composer Stop");
    check(Working(Desktop::OpenCode, L"중지", L"composer-submit", L"", true, false), "OpenCode localized composer");
    check(!Working(Desktop::OpenCode, L"stop", L"", L"", true, false), "OpenCode browser/shell stop rejected");
    check(!Working(Desktop::OpenCode, L"send", L"composer-submit", L"", true, true), "OpenCode idle composer");
    check(SessionStart(1000, 0, false, true) == 1000, "activity starts at detection");
    check(SessionStart(9000, 1000, true, true) == 1000, "steady-state elapsed time preserved");
    check(SessionStart(10000, 1000, true, false) == 10000, "different window starts new turn");
    check(SessionStart(20000, 1000, false, true) == 20000, "idle-to-busy starts new turn");
    std::cout << count - failed << "/" << count << " assistant policy checks passed\n";
    return failed ? 1 : 0;
}
