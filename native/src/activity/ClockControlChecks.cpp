#include "activity/ClockControls.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>
#include <objbase.h>
#include "core/Json.h"
#include "core/Log.h"

namespace otb::clock_controls {
namespace {
int invoked = 0;
LRESULT CALLBACK Fixture(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        ++invoked;
        if (LOWORD(w) == 1501) SetWindowTextW(HWND(l), invoked % 2 ? L"Paused, Start" : L"Pause");
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
}  // namespace
static bool CheckClockActions(bool& passed, Json& checks, auto& check, HWND& window) {
    ShowWindow(window, SW_SHOWNOACTIVATE);
    auto invoke = [&](Action action, bool fixture = true, HANDLE stop = nullptr) {
        std::atomic<bool> finished{false};
        bool ok = false;
        std::thread thread([&] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            ok = Invoke(window, Target{}, action, stop, fixture);
            if (SUCCEEDED(com)) CoUninitialize();
            finished = true;
        });
        while (!finished) {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            Sleep(3);
        }
        thread.join();
        return ok;
    };
    check(L"Owned Win32 button receives real UIA Invoke", invoke(Action::Pause) && invoked == 1);
    check(L"Pause already paused is idempotent", invoke(Action::Pause) && invoked == 1);
    check(L"Resume ignores preceding paused announcement", invoke(Action::Resume) && invoked == 2);
    check(L"Reset invokes its own button", invoke(Action::Reset) && invoked == 3);
    check(L"Isolated run refuses production invocation", !invoke(Action::Pause, false) && invoked == 3);
    HANDLE cancelled = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    check(L"Cancelled command cannot invoke", !invoke(Action::Pause, true, cancelled) && invoked == 3);
    CloseHandle(cancelled);
    DestroyWindow(window);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Synthetic timer groups and UIA Invoke on owned native buttons only; no source app invocation or live hive writes")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"clock-control-checks.json") << report.Serialize();
    return passed;
}

static void CheckControlSelection(auto& check) {
    std::vector<Control> controls{
        {L"TimerPlayPauseButton", L"Pause", L"", L"a", 50000, true},
        {L"TimerNameText", L"Tea", L"", L"a", 50020, true},
        {L"TimerResetButton", L"Reset", L"", L"a", 50000, true},
        {L"TimerPlayPauseButton", L"Start", L"", L"b", 50000, true},
        {L"TimerNameText", L"Coffee", L"", L"b", 50020, true},
        {L"TimerResetButton", L"Reset", L"", L"b", 50000, false},
        {L"StopwatchPlayPauseButton", L"Pause", L"", L"", 50000, true},
        {L"StopwatchLapButton", L"Lap", L"", L"", 50000, true}
    };
    Target tea{false, L"guid-a", L"Tea", 12};
    check(L"Exact label scoped to unique timer group", Pick(controls, tea, Action::Pause) == 0);
    check(L"Reset belongs to that timer", Pick(controls, tea, Action::Reset) == 2);
    Target coffee{false, L"guid-b", L"Coffee", 5};
    check(L"Second timer never invokes the first", Pick(controls, coffee, Action::Resume) == 3);
    check(L"Disabled reset is rejected", Pick(controls, coffee, Action::Reset) == -1);
    controls[4].name = L"Tea";
    check(L"Duplicate timer names are rejected", Pick(controls, tea, Action::Pause) == -1);
    check(L"Missing timer never falls back to another", Pick(controls, Target{false, L"missing", L"Missing", 0}, Action::Pause) == -1);
    check(L"Timer cannot receive a lap command", Pick(controls, tea, Action::Lap) == -1);
    check(L"Stopwatch direct transport selected", Pick(controls, Target{true}, Action::Pause) == 6);
    check(L"Stopwatch lap selected", Pick(controls, Target{true}, Action::Lap) == 7);
}

bool Check() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    CheckControlSelection(check);

    WNDCLASSW type{};
    type.lpfnWndProc = Fixture;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.ClockControlFixture";
    RegisterClassW(&type);
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName, L"Owned timer fixture", WS_OVERLAPPEDWINDOW,
                                  40, 80, 280, 160, nullptr, nullptr, type.hInstance, nullptr);
    CreateWindowW(L"BUTTON", L"Pause", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 10, 10, 100, 40, window, HMENU(1501), type.hInstance, nullptr);
    CreateWindowW(L"BUTTON", L"Reset", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 120, 10, 100, 40, window, HMENU(1502), type.hInstance, nullptr);
    return CheckClockActions(passed, checks, check, window);
}
}  // namespace otb::clock_controls
