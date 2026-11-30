#include "shell/OutsideRun.h"

#include <windows.h>

#include "shell/LogonTask.h"

namespace otb::outside {

namespace {
const wchar_t* const kNames[] = {L"ok", L"fail", L"cancel"};

std::wstring EventName(const std::wstring& token, int which) { return L"Local\\OneTaskBar.Native.Done." + token + L"." + kNames[which]; }
}  // namespace

Result Run(const std::wstring& arguments, int seconds) {
    std::wstring token = std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
    HANDLE events[3];
    for (int i = 0; i < 3; ++i) events[i] = CreateEventW(nullptr, TRUE, FALSE, EventName(token, i).c_str());
    Result result = Result::kFailed;
    // The consent window, if the copy asks for one, may come to the front.
    AllowSetForegroundWindow(ASFW_ANY);
    if (events[0] && events[1] && events[2] && logon::RunOnce(arguments + L" --done " + token)) {
        DWORD wait = WaitForMultipleObjects(3, events, FALSE, DWORD(seconds) * 1000);
        result = wait == WAIT_OBJECT_0 ? Result::kDone : wait == WAIT_OBJECT_0 + 2 ? Result::kCancelled : wait == WAIT_TIMEOUT ? Result::kTimedOut : Result::kFailed;
    }
    logon::RemoveOnce();
    for (HANDLE event : events)
        if (event) CloseHandle(event);
    return result;
}

void Finish(const std::wstring& commandLine, Result result) {
    std::wstring token = Word(commandLine, L"--done");
    if (token.empty()) return;
    int which = result == Result::kDone ? 0 : result == Result::kCancelled ? 2 : 1;
    if (HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, EventName(token, which).c_str())) {
        SetEvent(event);
        CloseHandle(event);
    }
}

std::wstring Word(const std::wstring& commandLine, const std::wstring& name) {
    size_t at = commandLine.find(name + L" ");
    if (at == std::wstring::npos) return L"";
    size_t from = at + name.size() + 1, to = commandLine.find(L' ', from);
    return commandLine.substr(from, to == std::wstring::npos ? std::wstring::npos : to - from);
}

}  // namespace otb::outside
