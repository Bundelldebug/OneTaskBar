#include "launcher/NowBar.h"
#include "PanelProbe.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include <filesystem>
#include <fstream>

namespace otb {
namespace nowbar_order_checks {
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
bool Above(HWND first, HWND second) {
    for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT)) {
        if (window == first)
            return true;
        if (window == second)
            return false;
    }
    return false;
}
}

bool NowBar::CheckOrder() {
    using namespace nowbar_order_checks;
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json checks = Json::Array(), diagnostics = Json::Array();
    bool passed = true;
    auto record = [&](const wchar_t* name, bool ok) {
        Json item = Json::Object();
        item.Set("name", Json::Of(std::wstring(name)));
        item.Set("passed", Json::Of(ok));
        checks.Push(std::move(item));
        passed = passed && ok;
    };
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.NowBarOrderCover";
    type.hbrBackground = static_cast<HBRUSH>(GetStockObject(GRAY_BRUSH));
    RegisterClassW(&type);
    HWND cover = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, type.lpszClassName, L"Owned opaque cover", WS_POPUP,
                                 0, 0, 400, 400, nullptr, nullptr, type.hInstance, nullptr);
    auto inspect = [&](const wchar_t* phase, HWND bar, bool positioned, DWORD error) {
        Json row = Json::Object();
        row.Set("phase", Json::Of(std::wstring(phase)));
        row.Set("coverCreated", Json::Of(IsWindow(cover) != FALSE));
        row.Set("positioned", Json::Of(positioned));
        row.Set("error", Json::Of(double(error)));
        row.Set("coverVisible", Json::Of(IsWindowVisible(cover) != FALSE));
        row.Set("coverTopmost", Json::Of((GetWindowLongPtrW(cover, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0));
        row.Set("barTopmost", Json::Of((GetWindowLongPtrW(bar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0));
        row.Set("coverAbove", Json::Of(Above(cover, bar)));
        diagnostics.Push(std::move(row));
    };
    HWND foreground = GetForegroundWindow();
    {
        NowBar bar([] { return 700.f; }, [] { return 650.f; });
        bar.ProbeShow(false);
        Pump(1000);
        RECT before{};
        GetWindowRect(bar.Handle(), &before);
        SetLastError(0);
        bool coverPlaced = SetWindowPos(cover, HWND_TOPMOST, before.left, before.top, before.right - before.left, before.bottom - before.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
        DWORD showError = GetLastError();
        inspect(L"initial cover show", bar.Handle(), coverPlaced, showError);
        // A newly shown nonactivating popup need not take the requested order until its show is committed.
        // Establish the visible topmost cover before testing expansion; do not count a failed setup as an order bug.
        Pump(100);
        SetLastError(0);
        coverPlaced = SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != FALSE;
        inspect(L"visible cover placed", bar.Handle(), coverPlaced, GetLastError());
        record(L"Owned opaque topmost cover initially occludes the compact host", cover && Above(cover, bar.Handle()));
        bar.SetExpanded(true);
        Pump(1100);
        RECT opened{};
        GetWindowRect(bar.Handle(), &opened);
        record(L"Same-size host expansion raises the player above its cover", EqualRect(&before, &opened) && Above(bar.Handle(), cover));
        record(L"Expanded player owns one foreground subscription", bar.orderHook != nullptr);
        record(L"Expanded player retains the previous foreground window", GetForegroundWindow() == foreground);
        record(L"Expanded player picture", SaveProbeWindow(bar.Handle(), DataFolder() + L"\\nowbar-order-open.png"));
        SetWindowPos(bar.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        Pump(80);
        record(L"Expanded player rejects accidental topmost demotion without activating", (GetWindowLongPtrW(bar.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) && GetForegroundWindow() == foreground);
        SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        PostMessageW(bar.Handle(), kOrderMessage, 0, 0);
        Pump(100);
        record(L"Queued order repair raises without moving, resizing or taking focus", Above(bar.Handle(), cover) && GetForegroundWindow() == foreground);
        RECT repaired{};
        GetWindowRect(bar.Handle(), &repaired);
        record(L"Order-only repair preserves the host rectangle", EqualRect(&opened, &repaired));
        bar.Fold();
        Pump(1000);
        record(L"Fold removes its subscription and settles its animation", !bar.orderHook && !bar.orderPosted && !FrameClock::Instance().Running(&bar));
        SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        inspect(L"folded cover before retired message", bar.Handle(), true, GetLastError());
        bool posted = PostMessageW(bar.Handle(), kOrderMessage, 0, 0) != FALSE;
        MSG retired{};
        bool queued = PeekMessageW(&retired, bar.Handle(), kOrderMessage, kOrderMessage, PM_REMOVE) != FALSE;
        if (queued)
            DispatchMessageW(&retired);
        record(L"Retired order message was actually queued and dispatched", posted && queued);
        inspect(L"folded cover after retired message", bar.Handle(), true, GetLastError());
        record(L"A retired order message does not raise the folded capsule", Above(cover, bar.Handle()));
        bar.SetExpanded(true);
        Pump(1000);
        bar.Conceal(true);
        PostMessageW(bar.Handle(), kOrderMessage, 0, 0);
        Pump(700);
        record(L"Fullscreen conceal hides and retires order work", !IsWindowVisible(bar.Handle()) && !bar.orderHook && !bar.orderPosted);
        bar.Conceal(false);
        Pump(1000);
        record(L"Unconceal returns a folded capsule without a subscription", IsWindowVisible(bar.Handle()) && !bar.Expanded() && !bar.orderHook);
        bar.SetExpanded(true);
        Pump(700);
    }
    record(L"Destruction retires all foreground subscriptions and animation steps", !FrameClock::Instance().Active());
    DestroyWindow(cover);
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("diagnostics", std::move(diagnostics));
    report.Set("scope", Json::Of(std::wstring(L"Owned opaque overlap, actual SetWindowPos demotion, queued order messages, no global input or real app foreground change")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"nowbar-order-checks.json", std::ios::binary) << report.Serialize();
    return passed;
}
}
