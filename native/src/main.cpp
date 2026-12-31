#include "StartupCommands.h"
#include "gfx/Colours.h"
#include <windows.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <objbase.h>
#include <roapi.h>

#include <cstdio>
#include <memory>
#include <string>

#include "custom/ClipboardPanel.h"
#include "custom/LiveSources.h"
#include "custom/InputIndicator.h"
#include "custom/Power.h"
#include "custom/CrashLog.h"
#include "core/Background.h"
#include "core/Log.h"
#include "shell/Recovery.h"
#include "shell/WindowActivation.h"
#include "shell/WindowTable.h"
#include "gfx/FrameClock.h"
#include "gfx/FramePacer.h"
#include "gfx/Surface.h"
#include "gfx/Graphics.h"
#include "gfx/WinComp.h"
#include "desktop/MediaFlight.h"
#include "dock/Dock.h"
#include <string_view>
#include "shell/AdminSupport.h"
#include "shell/DesktopMenuEntry.h"
#include "shell/Maintenance.h"
#include "shell/OutsideRun.h"
#include "core/RustFeatures.h"
#include "shell/AppControl.h"
#include "shell/Takeover.h"
#include "ui/DockLook.h"
#include "ui/Draw.h"
#include "system/NotificationActivation.h"
#include "system/NotificationCenterRoute.h"
#include "system/OsdGate.h"
#include "system/ToastGate.h"
#include "shell/DataStore.h"
#include "shell/PackageIdentity.h"
#include "shell/PhoneCompanion.h"
#include "island/Island.h"
#include "shell/Icons.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"
#include "gfx/ProbeScreen.h"

using namespace otb;

namespace {

constexpr std::wstring_view kInstance = L"Local\\OneTaskBar.Native";
const wchar_t* kIslandTitle = L"One TaskBar · island";

double ProcessCpuMs() {
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto value = [](const FILETIME& f) { return (ULONGLONG(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10000.0; };
    return value(kernel) + value(user);
}

COLORREF ScreenPixel(int x, int y) {
    HDC screen = probe_screen::Read();
    COLORREF color = GetPixel(screen, x, y);
    ReleaseDC(nullptr, screen);
    return color;
}

// Screen point of a DIP position inside the island window.
POINT IslandPoint(const Island& island, float x, float y) {
    RECT window;
    GetWindowRect(island.Handle(), &window);
    return POINT{window.left + LONG(x * island.Scale()), window.top + LONG(y * island.Scale())};
}

struct ProbeResult {
    std::string text;
    bool passed = true;
    void Check(bool value, const std::string& name) {
        if (!value) passed = false;
        text += "\"" + name + "\":" + (value ? "true" : "false") + ",";
    }
};

static void CheckGlassPanel(auto& result, auto& pump) {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    int cx = (info.rcWork.left + info.rcWork.right) / 2, cy = (info.rcWork.top + info.rcWork.bottom) / 2;
    COLORREF before = ScreenPixel(cx, cy);
    Surface glass(L"One TaskBar · glass probe", true, true);
    float scale = glass.Scale();
    int width = int(240 * scale), height = int(140 * scale);
    glass.Place(cx - width / 2, cy - height / 2, width, height);
    auto box = D2D1::RectF(0, 0, 240, 140);
    glass.SetGlassShape(box, 28, true);
    glass.Draw([&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kTipFace, .55f), brush.Put());
        auto shape = Squircle(box, 28);
        if (shape) context->FillGeometry(shape.Get(), brush.Get());
    });
    glass.Show();
    pump(600);
    COLORREF after = ScreenPixel(cx, cy);
    int change = abs(GetRValue(after) - GetRValue(before)) + abs(GetGValue(after) - GetGValue(before)) + abs(GetBValue(after) - GetBValue(before));
    result.Check(change > 30, "glassPanelIsComposedOnScreen");
    result.text += "\"glassChange\":" + std::to_string(change) + ",";
    glass.Hide();
}

static void CheckIslandWidth(Island& island, auto& result, auto& pump, int& framesBefore) {
    auto wide = island.Shape();
    result.Check(wide.right - wide.left > 150, "volumeWidensThePill");
    result.Check(FrameClock::Instance().Frames() - framesBefore >= 20, "animationRanFrames");
    POINT tile = IslandPoint(island, wide.left + 49, (wide.top + wide.bottom) / 2);
    COLORREF tileColor = ScreenPixel(tile.x, tile.y);
    result.Check(GetRValue(tileColor) > 180 && GetGValue(tileColor) > 180, "volumeBarFilled");
    island.ShowCharge(77);
    pump(700);
    auto charge = island.Shape();
    tile = IslandPoint(island, charge.left + 49, (charge.top + charge.bottom) / 2);
    tileColor = ScreenPixel(tile.x, tile.y);
    result.Check(GetBValue(tileColor) > 180 && GetRValue(tileColor) < 120, "chargeBarBlue");
    pump(3400);
    result.Check(island.Shape().right - island.Shape().left < 50, "returnsToIdle");
    double cpu = ProcessCpuMs();
    pump(3000);
    double idleCpu = ProcessCpuMs() - cpu;
    // The probe loop itself sleeps in 5 ms steps; anything near a scheduler tick or two is idle.
    result.Check(idleCpu < 40, "idleCpuNearZero");
    // Glass: a squircle of live backdrop blur under a light film, in the middle of the primary display.
    {
        CheckGlassPanel(result, pump);
    }
    int frames = FrameClock::Instance().Frames();
    // Three animations of well under a second each: a paced loop draws a few hundred frames even at 144 Hz, a spinning
    // one draws thousands.
    result.Check(frames < 900, "framesFollowTheDisplay");
    std::string json = "{" + result.text + "\"idleCpuMs3s\":" + std::to_string(idleCpu) + ",\"frames\":" + std::to_string(frames) +
                       ",\"pacer\":\"" + FramePacer::Instance().Method() + "\",\"passed\":" + (result.passed ? "true" : "false") + "}";
    std::wstring path = DataFolder() + L"\\native-probe.json";
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file) {
        std::fwrite(json.data(), 1, json.size(), file);
        std::fclose(file);
    }
    Log("probe", json);
}

// A self-check of the native path on the real desktop: the island must actually be on screen in the expected
// colours, and the process must stay asleep while nothing moves.
void RunProbe(Island& island) {
    ProbeResult result;
    auto pump = [](DWORD milliseconds) {
        DWORD until = GetTickCount() + milliseconds;
        while (GetTickCount() < until) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (FrameClock::Instance().Active()) {
                FrameClock::Instance().Tick();
                FramePacer::Instance().Wait();
            } else {
                Sleep(5);
            }
        }
    };
    pump(400);
    auto idle = island.Shape();
    POINT middle = IslandPoint(island, (idle.left + idle.right) / 2, (idle.top + idle.bottom) / 2);
    COLORREF idleColor = ScreenPixel(middle.x, middle.y);
    result.Check(GetRValue(idleColor) < 30 && GetGValue(idleColor) < 30 && GetBValue(idleColor) < 30, "idlePillIsBlackOnScreen");
    int framesBefore = FrameClock::Instance().Frames();
    island.ShowVolume(42, false);
    pump(700);
    CheckIslandWidth(island, result, pump, framesBefore);
}

// The dock on the real desktop: pins read from the C# data, running windows matched to them, and the apps pill drawn
// on screen over whatever is behind it.
}  // namespace

void otb::startup::RunDockProbe(Dock& dock) {
    ProbeResult result;
    DWORD until = GetTickCount() + 1500;
    MSG message;
    while (GetTickCount() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(10);
    }
    size_t pinned = 0, running = 0, windows = 0;
    for (const auto& item : dock.Items()) {
        if (item.pinned) ++pinned;
        if (!item.windows.empty()) ++running;
        windows += item.windows.size();
    }
    result.Check(pinned > 0, "pinsLoadedFromLegacyData");
    result.Check(windows > 0, "runningWindowsFound");
    RECT box;
    GetWindowRect(dock.AppsWindow(), &box);
    COLORREF middle = ScreenPixel(box.left + 4, (box.top + box.bottom) / 2);
    // The film over the blur is dark, so the pill's edge is darker than a light page behind would be.
    result.Check(IsWindowVisible(dock.AppsWindow()) && box.right - box.left > 100, "appsPillOnScreen");
    std::string json = "{" + result.text + "\"pinned\":" + std::to_string(pinned) + ",\"runningItems\":" + std::to_string(running) +
                       ",\"windows\":" + std::to_string(windows) + ",\"edgePixel\":" + std::to_string(unsigned(middle)) +
                       ",\"passed\":" + (result.passed ? "true" : "false") + "}";
    std::wstring path = DataFolder() + L"\\native-dock-probe.json";
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file) {
        std::fwrite(json.data(), 1, json.size(), file);
        std::fclose(file);
    }
    Log("dock-probe", json);
}

namespace {

std::optional<int> ProcessHandoff(std::wstring& arguments) {
    // --guard <process>: waits for the replacing app and gives the taskbar back if it ended without doing so;
    // --restore does that now.
    if (size_t at = arguments.find(L"--guard "); at != std::wstring::npos) {
        int code = takeover::Guard(DWORD(wcstoul(arguments.c_str() + at + 8, nullptr, 10)));
        notification_center::Recover();
        OsdGate::Recover();
        ToastGate::Recover();
        MediaFlight::Recover();
        // The app crashed while it was the taskbar: it comes back.
        if (code != recovery::kRestart) return code;
        recovery::StartAgain(arguments.find(L"--unpackaged") == std::wstring::npos ? L"--replace" : L"--replace --unpackaged");
        return 0;
    }
    // --center-test: looks up the test notification "OneTaskBar 확인" in the Windows centre without pressing it.
    if (arguments.find(L"--center-test") != std::wstring::npos) {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool reached = notification_center::Open({L"Windows PowerShell", L"OneTaskBar 확인", L"알림 열기 검사"}, false);
        if (SUCCEEDED(ready)) CoUninitialize();
        return reached ? 0 : 1;
    }
    if (arguments.find(L"--restore") != std::wstring::npos) {
        takeover::Restore();
        notification_center::Recover();
        ToastGate::Recover();
        OsdGate::Recover();
        MediaFlight::Recover();
        return 0;
    }
    // --after <process>: started by the settings to take its place (the taskbar replacement switched).
    if (size_t at = arguments.find(L"--after "); at != std::wstring::npos) {
        if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, DWORD(wcstoul(arguments.c_str() + at + 8, nullptr, 10)))) {
            WaitForSingleObject(old, 20000);
            CloseHandle(old);
        }
        arguments.erase(at, arguments.find_first_not_of(L"0123456789", at + 8) == std::wstring::npos
                                ? std::wstring::npos
                                : arguments.find_first_not_of(L"0123456789", at + 8) - at);
    }
    return std::nullopt;
}

std::optional<int> MaintenanceCommand(std::wstring& arguments) {
    // The administrator support's processes and the plain copy that writes the desktop's right-click entry. All of them
    // stay outside the package and do one thing.
    if (arguments.find(L"--admin-helper") != std::wstring::npos) return admin::RunHelper();
    if (arguments.find(L"--admin-register") != std::wstring::npos) return admin::RunRegister(arguments);
    if (arguments.find(L"--admin-elevate") != std::wstring::npos) {
        admin::RunElevate(arguments);
        return 0;
    }
    if (arguments.find(L"--desktop-menu ") != std::wstring::npos) {
        bool done = menu_entry::Apply(outside::Word(arguments, L"--desktop-menu") == L"on");
        outside::Finish(arguments, done ? outside::Result::kDone : outside::Result::kFailed);
        return done ? 0 : 1;
    }
    // Maintenance, outside the package for the same reason (shell/Maintenance).
    if (arguments.find(L"--link-notifications") != std::wstring::npos) {
        outside::Result result = maintenance::RunLinkNotifications();
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    if (arguments.find(L"--install-update ") != std::wstring::npos) {
        outside::Result result = maintenance::RunInstallUpdate(arguments);
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    if (arguments.find(L"--remove-classic") != std::wstring::npos) {
        outside::Result result = maintenance::RunRemoveClassic();
        outside::Finish(arguments, result);
        return result == outside::Result::kDone ? 0 : 1;
    }
    // --open-panel widgets: the desktop's right-click entry asks the running app for the widget menu.
    if (arguments.find(L"--open-panel widgets") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(control, AppControl::kWidgetsMessage, 0, 0);
        }
        return 0;
    }
    return std::nullopt;
}

std::optional<int> ExistingInstance(std::wstring& arguments) {
    // The installed copy takes the app's identity first (Windows notifications need it).
    // --settings: the running app opens its settings window (a first start opens it itself).
    if (arguments.find(L"--settings") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(control, AppControl::kSettingsMessage, 0, 0);
            return 0;
        }
    }
    if (arguments.find(L"--stop") == std::wstring::npos && identity::Relaunch(arguments)) return 0;
    if (arguments.find(L"--stop") != std::wstring::npos) {
        if (HWND control = FindWindowW(AppControl::kClass, nullptr)) {
            PostMessageW(control, WM_CLOSE, 0, 0);
            return 0;
        }
        HWND running = FindWindowW(L"OneTaskBar.Native.Surface", kIslandTitle);
        if (running) PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    return std::nullopt;
}

void ShowGlassDemo() {
    // A glass panel held on screen for five seconds, to look at the blur by eye or in a screenshot.
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    Surface glass(L"One TaskBar · glass demo", true, true);
    float scale = glass.Scale();
    int width = int(380 * scale), height = int(240 * scale);
    glass.Place((info.rcWork.left + info.rcWork.right - width) / 2, (info.rcWork.top + info.rcWork.bottom - height) / 2, width, height);
    auto box = D2D1::RectF(0, 0, 380, 240);
    glass.SetGlassShape(box, 34, true);
    glass.Draw([&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kTipShade, .38f), brush.Put());
        auto shape = Squircle(box, 34);
        if (shape) context->FillGeometry(shape.Get(), brush.Get());
        brush->SetColor(D2D1::ColorF(colour::kWhite, .22f));
        if (shape) context->DrawGeometry(shape.Get(), brush.Get(), 1.f);
        brush->SetColor(D2D1::ColorF(colour::kWhite, 1));
        Text::Draw(context, L"네이티브 유리 · Direct2D + Composition", Text::Format(15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center), box,
                   brush.Get());
    });
    glass.Show();
    DWORD until = GetTickCount() + 5000;
    MSG message;
    while (GetTickCount() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        Sleep(15);
    }
}

int RunWithGraphics(const std::wstring& arguments, bool probe, bool glassDemo) {
    Graphics::Instance().Create(arguments.find(L"--device-lost") != std::wstring::npos);
    wc::Compositor::Instance().Create();
    // --replace: this app is the taskbar (not beside the running C# app, which already is).
    bool replace = arguments.find(L"--replace") != std::wstring::npos && !data::CSharpRunning() && !probe && !glassDemo;
    // The island only when the setting asks for it (the probe tests it either way).
    std::unique_ptr<Island> island;
    Island::holdsBand = replace;
    if (probe || (!style::companionBar && Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DynamicIsland"].Bool(false))) island = std::make_unique<Island>();
    // Started by the sign-in task, this can come before Explorer's taskbar exists: how the taskbar was is only
    // read, and the screen edge only taken, once it is there.
    for (int waited = 0; replace && !FindWindowW(L"Shell_TrayWnd", nullptr) && waited < 60000; waited += 200) Sleep(200);
    // The taskbar may only now exist.
    if (island) island->Refresh();
    std::unique_ptr<AppControl> control;
    if (!probe && !glassDemo) control = std::make_unique<AppControl>(replace);
    startup::ReloadPopupPolicy(replace);
    startup::ReloadStartKeys();
    Log("app", "started");
    int exitCode = 0;
    if (probe) RunProbe(*island);
    else if (glassDemo) ShowGlassDemo();
    else {
        exitCode = startup::RunShell(arguments, replace, island, control);
        // Not kept alive by a worker that waits for another program.
        otb_exit_within(10000, exitCode);
    }
    // Every COM object goes before COM itself: the visible parts first, then caches, then the shared devices.
    island.reset();
    control.reset();  // gives the taskbar back
    // Stop live background workers before finishing shared jobs and releasing COM/WinRT.
    clipboard_history::Stop();
    window_table::Stop();
    custom::StopLive();
    custom::StopInputIndicator();
    custom::StopPower();
    dock_look::StopSampler();
    background::Finish(2000);
    Icons::Clear();
    ClearPhone();
    wc::Compositor::Instance().Release();
    Graphics::Instance().Release();
    return exitCode;
}

int RunApplication(const std::wstring& arguments) {
    bool probe = arguments.find(L"--probe") != std::wstring::npos;
    bool glassDemo = arguments.find(L"--glass-demo") != std::wstring::npos;
    const std::wstring_view control = AppControl::kClass;
    const bool taken = !otb_single_claim(kInstance.data(), kInstance.size(), control.data(), control.size(), 12000);
    // The timing of the transitions runs beside the app in use: its own data copy, and it replaces nothing.
    const bool beside = GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) && GetEnvironmentVariableW(L"ONETASKBAR_PROBE_MOTIONS", nullptr, 0) &&
                        arguments.find(L"--panel-probe") != std::wstring::npos && arguments.find(L"--replace") == std::wstring::npos;
    if (taken && !beside) {
        Log("app", "already running");
        return 0;
    }
    // A single-threaded Windows Runtime apartment: COM, WinRT activation and the composition dispatcher queue.
    RoInitialize(RO_INIT_SINGLETHREADED);
    int code = 0;
    // A check reports its failure; the app itself is started again.
    const bool comesBack = !glassDemo && arguments.find(L"probe") == std::wstring::npos;
    const int failed = comesBack ? recovery::kRestart : 1;
    try {
        code = RunWithGraphics(arguments, probe, glassDemo);
    } catch (const HrError& error) {
        Log("app", std::string("failed: ") + error.what + " hr=" + std::to_string(long(error.hr)));
        code = failed;
    } catch (const std::exception& error) {
        Log("app", std::string("failed: ") + error.what());
        code = failed;
    }
    if (!probe) otb_exit_within(10000, code);
    activation::Shutdown();
    RoUninitialize();
    // The name goes with the process: a start meanwhile waits for this one instead of running beside it.
    if (code != recovery::kRestart) return code;
    otb_single_release();
    if (comesBack) recovery::StartAgain(arguments.find(L"--device-lost") == std::wstring::npos ? arguments + L" --device-lost" : arguments);
    return 0;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int) {
    // An existing external status-line command must not accidentally launch or replace the desktop shell.
    // Retired hook: no stdin, output, credentials, settings, files, network or account calls.
    if (commandLine) {
        std::wstring_view args(commandLine);
        const auto first = args.find_first_not_of(L" \t");
        if (first != args.npos) {
            args.remove_prefix(first);
            if (args.substr(0, args.find_first_of(L" \t")) == L"--claude-statusline") return 0;
        }
    }
    struct LiveShutdown {
        ~LiveShutdown() {
            clipboard_history::Stop();
            window_table::Stop();
            custom::StopLive();
            custom::StopInputIndicator();
            custom::StopPower();
            dock_look::StopSampler();
        }
    } liveShutdown;
    std::wstring arguments = commandLine ? commandLine : L"";
    // a start made by the shell for an elevated one (identity) takes the words that one was given.
    if (arguments.find_first_not_of(L" \t") == std::wstring::npos && identity::Current()) arguments = identity::HandedArguments();
    custom::InstallCrashLog();
    if (auto result = ProcessHandoff(arguments)) return *result;
    if (auto result = MaintenanceCommand(arguments)) return *result;
    if (auto result = ExistingInstance(arguments)) return *result;
    style::Reload();
    if (auto result = startup::RunProbeCommand(arguments)) return *result;
    return RunApplication(arguments);
}
