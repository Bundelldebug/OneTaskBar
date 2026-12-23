#include <algorithm>
#include <functional>

#include "core/Log.h"
#include "shell/WindowTable.h"

namespace otb::window_table {

namespace {

constexpr UINT kAnswer = WM_APP + 1;
int answers = 0;

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == kAnswer) return ++answers;
    return DefWindowProcW(window, message, w, l);
}

int WaitForAnswers(int wanted) {
    const ULONGLONG until = GetTickCount64() + 3000;
    MSG message;
    while (answers < wanted && GetTickCount64() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(1);
    }
    return answers;
}

double Milliseconds(const std::function<void()>& work) {
    LARGE_INTEGER frequency, from, to;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&from);
    work();
    QueryPerformanceCounter(&to);
    return double(to.QuadPart - from.QuadPart) * 1000 / double(frequency.QuadPart);
}

double Median(const std::function<void()>& work) {
    std::vector<double> all;
    for (int i = 0; i < 101; ++i) all.push_back(Milliseconds(work));
    std::nth_element(all.begin(), all.begin() + 50, all.end());
    return all[50];
}

}  // namespace

// Reads the windows that are open now; changes none.
bool SelfTest() {
    bool passed = true;
    auto check = [&passed](bool ok, const char* name) {
        Log("window-table", std::string(ok ? "pass " : "FAIL ") + name);
        passed = passed && ok;
    };
    WNDCLASSW type{};
    type.lpfnWndProc = &Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.Native.WindowTableCheck";
    RegisterClassW(&type);
    HWND target = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);

    const std::vector<AppWindow> read = ListAppWindows();
    bool same = true;
    for (const auto& window : read) {
        const AppWindow whole = WindowIdentity(window.handle);
        same = same && (!whole.handle || (whole.executable == window.executable && whole.started == window.started));
    }
    check(same, "remembered programs match what Windows says now");
    const List first = Latest();
    check(first && first->size() == read.size(), "the first list is there at once");
    for (int i = 0; i < 20; ++i) Request(target, kAnswer);
    check(WaitForAnswers(1) >= 1 && answers <= 3, "a burst is answered together");
    const List second = Latest();
    answers = 0;
    Request(target, kAnswer);
    WaitForAnswers(1);
    const bool still = ListAppWindows().size() == second->size();
    check(!still || Latest() == second, "nothing changed: the same list");

    const double remembered = Median([] { ListAppWindows(); });
    const double asked = Median([&read] {
        for (const auto& window : read) {
            DWORD process = 0;
            GetWindowThreadProcessId(window.handle, &process);
            ReadProcessFacts(process);
        }
    });
    const double interface_ = Median([target] { Request(target, kAnswer); });
    Log("window-table", std::to_string(read.size()) + " windows; ms: list " + std::to_string(remembered) + ", asking every process " + std::to_string(asked) +
                            ", a request " + std::to_string(interface_));
    Stop();
    answers = 0;
    Request(target, kAnswer);
    Sleep(50);
    WaitForAnswers(0);
    check(answers == 0, "nothing after the end");
    DestroyWindow(target);
    return passed;
}

}  // namespace otb::window_table
