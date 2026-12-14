#include "shell/WindowActivation.h"
#include "shell/AppWindows.h"
#include "launcher/Switcher.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>

namespace otb::activation_checks {
struct Node {
    COLORREF color = RGB(60, 130, 215);
    const wchar_t* hint = nullptr;
    std::atomic<unsigned> nulls{0}, cancels{0}, focuses{0};
    std::atomic<bool> slow{false};
    bool worker = false;
};
void Pump(DWORD milliseconds) {
    auto end = GetTickCount64() + milliseconds;
    while (GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early())
            FrameClock::Instance().Tick();
        Sleep(4);
    }
}
LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* node = reinterpret_cast<Node*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        node = static_cast<Node*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(node));
    }
    if (node) {
        if (message == WM_NULL) {
            ++node->nulls;
            if (node->slow)
                Sleep(250);
        } else if (message == WM_CANCELMODE) {
            ++node->cancels;
        } else if (message == WM_SETFOCUS) {
            ++node->focuses;
        } else if (message == WM_DESTROY && node->worker) {
            PostQuitMessage(0);
        } else if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT box{};
            GetClientRect(window, &box);
            HBRUSH brush = CreateSolidBrush(node->color);
            FillRect(dc, &box, brush);
            DeleteObject(brush);
            if (node->hint) {
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(255, 255, 255));
                InflateRect(&box, -20, -70);
                DrawTextW(dc, node->hint, -1, &box, DT_CENTER | DT_WORDBREAK);
            }
            EndPaint(window, &paint);
            return 0;
        }
    }
    return DefWindowProcW(window, message, w, l);
}
bool Register(const wchar_t* name) {
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = name;
    type.lpfnWndProc = Procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (RegisterClassW(&type))
        return true;
    WNDCLASSW existing{};
    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS && GetClassInfoW(type.hInstance, name, &existing) && existing.lpfnWndProc == Procedure;
}
HWND Window(const wchar_t* type, Node& node, int x, HWND owner = nullptr, DWORD extended = 0) {
    return CreateWindowExW(extended, type, L"Owned activation fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           x, 180, 440, 280, owner, nullptr, GetModuleHandleW(nullptr), &node);
}
bool Front(HWND window) {
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    Pump(40);
    return activation::ForegroundIs(window);
}
bool Above(HWND a, HWND b) {
    for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT)) {
        if (window == a)
            return true;
        if (window == b)
            return false;
    }
    return false;
}
unsigned RetryWindows() {
    unsigned count = 0;
    HWND window = nullptr;
    while ((window = FindWindowExW(HWND_MESSAGE, window, L"OneTaskBar.ActivationRetry", nullptr))) {
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        count += process == GetCurrentProcessId();
    }
    return count;
}
class Worker {
public:
    Worker(const wchar_t* type, HWND parent, Node& state) {
        state.worker = true;
        thread = std::thread([&, type, parent] {
            HWND own = parent ? CreateWindowExW(0, type, L"Owned hosted content", WS_CHILD | WS_VISIBLE,
                20, 20, 260, 100, parent, nullptr, GetModuleHandleW(nullptr), &state) : Window(type, state, 760);
            window = own;
            if (!own) {
                done = true;
                return;
            }
            MSG message;
            while (GetMessageW(&message, nullptr, 0, 0) > 0)
                DispatchMessageW(&message);
            done = true;
        });
        auto end = GetTickCount64() + 2500;
        while (!window && !done && GetTickCount64() < end)
            Pump(10);
    }
    ~Worker() {
        if (window)
            PostMessageW(window, WM_CLOSE, 0, 0);
        while (!done)
            Pump(10);
        thread.join();
    }
    HWND Get() const { return window; }
private:
    std::thread thread;
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> done{false};
};
}

namespace otb {
class ActivationChecks {
public:
    static void Switch(HWND source, HWND chosen, const std::function<void(const wchar_t*, bool)>& record) {
        using namespace activation_checks;
        WindowSwitcher switcher;
        Front(source);
        switcher.items = {AppWindow{source, L"Owned source", L"", L"", 0}, AppWindow{chosen, L"Owned chosen", L"", L"", 0}};
        switcher.selected = 1;
        switcher.origin = source;
        switcher.probing = true;
        switcher.Arrange();
        switcher.Finish(true);
        Pump(130);
        record(L"Actual switcher commit raises the selected owned window", activation::ForegroundIs(chosen) && Above(chosen, source));
        Front(source);
        switcher.items = {AppWindow{source, L"Owned source", L"", L"", 0}, AppWindow{chosen, L"Owned chosen", L"", L"", 0}};
        switcher.selected = 1;
        switcher.origin = source;
        switcher.probing = true;
        switcher.Arrange();
        switcher.Finish(false);
        Pump(100);
        record(L"Cancelled switcher leaves the source in front", activation::ForegroundIs(source));
    }
};

namespace activation {
static void CheckBackgroundActivation(auto& record, HWND& a, HWND& b) {
    using namespace activation_checks;
    RECT before{};
    GetWindowRect(a, &before);
    Request(a);
    Pump(140);
    RECT after{};
    GetWindowRect(a, &after);
    record(L"Background active window is raised without moving or resizing", ForegroundIs(a) && Above(a, b) && EqualRect(&before, &after));
    record(L"Foreground request preserves normal topmost policy", !(GetWindowLongPtrW(a, GWL_EXSTYLE) & WS_EX_TOPMOST));
    record(L"Request retry retires and detaches explicit input links", !Pending() && AttachedQueues() == 0);
    SetWindowPos(b, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    bool occludedActive = ForegroundIs(a) && Above(b, a);
    Request(a);
    Pump(100);
    record(L"Already-foreground window is explicitly raised above an occluding ordinary window", occludedActive && ForegroundIs(a) && Above(a, b));
    record(L"Raised owned window picture", SaveProbeWindow(a, DataFolder() + L"\\activation-raised.png"));
    HWND edit = CreateWindowExW(0, L"EDIT", L"Owned edit", WS_CHILD | WS_VISIBLE, 20, 20, 200, 30, a, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetFocus(edit);
    Request(a);
    Pump(100);
    record(L"An existing child edit retains keyboard focus", GetFocus() == edit);
    DestroyWindow(edit);
    ShowWindow(a, SW_MAXIMIZE);
    Pump(60);
    Front(b);
    Request(a);
    Pump(120);
    record(L"An already-maximized target remains maximized", IsZoomed(a) && ForegroundIs(a));
    ShowWindow(a, SW_MINIMIZE);
    Front(b);
    Request(a);
    Pump(150);
    record(L"A minimized maximized target restores to maximized", !IsIconic(a) && IsZoomed(a) && ForegroundIs(a));
    ShowWindow(a, SW_RESTORE);
    Pump(60);
}

static void CheckFrameActivation(auto& record, const wchar_t*& ordinary, HWND& a, HWND& b) {
    using namespace activation_checks;
    record(L"An intentionally topmost target remains topmost", (GetWindowLongPtrW(a, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    SetWindowPos(a, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Node thirdState;
    HWND third = Window(ordinary, thirdState, 650);
    Front(b);
    Request(a);
    Front(third);
    Pump(130);
    record(L"A later foreground choice cancels the pending retry", ForegroundIs(third) && !Pending());
    Request(a);
    Request(b);
    Pump(130);
    record(L"A newer explicit switch replaces the earlier retry", ForegroundIs(b) && !Pending());
    DestroyWindow(third);
    ActivationChecks::Switch(b, a, record);
    bool hostedClasses = Register(L"ApplicationFrameWindow") && Register(L"Windows.UI.Core.CoreWindow");
    record(L"Owned hosted-window classes registered", hostedClasses);
    if (hostedClasses) {
        Node frameState, coreState;
        HWND frame = Window(L"ApplicationFrameWindow", frameState, 380);
        {
            Worker core(L"Windows.UI.Core.CoreWindow", frame, coreState);
            record(L"Owned hosted content runs on another UI thread", core.Get() && GetWindowThreadProcessId(core.Get(), nullptr) != GetCurrentThreadId());
            record(L"Hosted child normalizes to its responsive frame", Root(core.Get()) == frame && ResponseTarget(core.Get()) == frame);
            Front(b);
            Request(core.Get());
            Pump(140);
            GUITHREADINFO gui{sizeof(gui)};
            bool focused = GetGUIThreadInfo(0, &gui) && gui.hwndFocus == core.Get();
            record(L"Hosted activation raises its frame and focuses its content", ForegroundIs(frame) && Above(frame, b) && focused);
            record(L"Hosted responsiveness probes never hit the CoreWindow", coreState.nulls == 0 && frameState.nulls > 0);
            record(L"Hosted queue attachments are released", AttachedQueues() == 0);
            record(L"Hosted frame picture", SaveProbeWindow(frame, DataFolder() + L"\\activation-hosted.png"));
        }
        DestroyWindow(frame);
    }
}

static void CheckSlowWindow(auto& record, const wchar_t*& ordinary, HWND& b, HWND& a) {
    using namespace activation_checks;
    {
        Node slowState;
        slowState.slow = true;
        Worker slow(ordinary, nullptr, slowState);
        Front(b);
        ULONGLONG begin = GetTickCount64();
        bool activated = Try(slow.Get());
        ULONGLONG took = GetTickCount64() - begin;
        record(L"A nonresponsive owned target does not block or borrow input queues", !activated && took < 180 && AttachedQueues() == 0 && ForegroundIs(b));
    }
    Front(b);
    Request(a);
    DestroyWindow(a);
    a = nullptr;
    Pump(130);
    record(L"Destroyed targets retire their pending retry", !Pending() && AttachedQueues() == 0);
    Request(b);
    Shutdown();
    Pump(100);
    record(L"Shutdown releases its message window and timer", !Pending() && RetryWindows() == 0 && AttachedQueues() == 0);
}

static bool CheckModalOwner(bool& passed, Json& checks, auto& record, const wchar_t*& ordinary, HWND& a, HWND& b,
    bool& setup) {
    using namespace activation_checks;
    record(L"Foreground setup uses only the fixture's source window", setup);
    if (setup) {
        CheckBackgroundActivation(record, a, b);
        Node modalState;
        HWND modal = Window(ordinary, modalState, 590, a);
        EnableWindow(a, FALSE);
        record(L"Disabled owner resolves to its visible enabled dialog", Target(a) == modal);
        Front(b);
        Request(a);
        Pump(120);
        record(L"The owned modal dialog receives activation", ForegroundIs(modal));
        EnableWindow(a, TRUE);
        DestroyWindow(modal);
        SetWindowPos(a, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        Request(a);
        Pump(100);
        CheckFrameActivation(record, ordinary, a, b);
        CheckSlowWindow(record, ordinary, b, a);
    }
    Shutdown();
    if (a)
        DestroyWindow(a);
    if (b)
        DestroyWindow(b);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Own foreground, modal, hosted cross-thread and nonresponsive windows; real Win32 activation and switcher commit; no injected keys/mouse or real application activation")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"activation-checks.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace activation

bool activation::Check() {
    using namespace activation_checks;
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    bool passed = true;
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json item = Json::Object();
        item.Set("name", Json::Of(std::wstring(name)));
        item.Set("passed", Json::Of(ok));
        checks.Push(std::move(item));
        passed = ok && passed;
    };
    const wchar_t* ordinary = L"OneTaskBar.ActivationFixture";
    record(L"Owned window classes registered", Register(ordinary));
    Node aState, bState;
    bState.color = RGB(230, 145, 55);
    HWND a = Window(ordinary, aState, 340), b = Window(ordinary, bState, 460);
    bool setup = a && b && Front(b);
    if (a && b && !setup) {
        bState.hint = L"클릭하면 창 전환 검사를 시작합니다.\n키보드와 마우스를 잠시 놓고 기다려 주세요.";
        SetWindowTextW(b, L"One TaskBar Alt+Tab 검사 — 한 번 클릭");
        SetWindowPos(b, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        InvalidateRect(b, nullptr, TRUE);
        auto until = GetTickCount64() + 90000;
        while (!ForegroundIs(b) && GetTickCount64() < until)
            Pump(20);
        setup = ForegroundIs(b);
        SetWindowPos(b, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        bState.hint = nullptr;
        SetWindowTextW(b, L"Owned activation fixture");
    }
    return CheckModalOwner(passed, checks, record, ordinary, a, b, setup);
}
}
