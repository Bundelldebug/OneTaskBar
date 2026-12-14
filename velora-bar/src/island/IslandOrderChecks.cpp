#include "island/Island.h"
#include "ui/MediaCard.h"
#include "ui/Style.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "PanelProbe.h"

#include <filesystem>
#include <fstream>

namespace otb {
namespace {
bool activatedOwnWindow = false;
void PumpOrder(DWORD duration) {
    const auto until = GetTickCount64() + duration;
    do {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) {
            FrameClock::Instance().Tick();
        }
        DWORD foregroundProcess = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcess);
        activatedOwnWindow = activatedOwnWindow || foregroundProcess == GetCurrentProcessId();
        Sleep(4);
    } while (GetTickCount64() < until);
}
bool Above(HWND first, HWND second) {
    for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT)) {
        if (window == first) {
            return true;
        }
        if (window == second) {
            return false;
        }
    }
    return false;
}
}  // namespace

void Island::CheckIslandThumbnail(auto& check, HWND& cover, auto& island, auto& sample) {
    int opened = 0;
    std::wstring app;
    island.probeOpenMedia = [&](const std::wstring& value) {
        ++opened;
        app = value;
    };
    bool clickable = false;
    for (const auto& spot : island.spots) {
        if (spot.id != kCover) {
            continue;
        }
        const float x = (spot.rect.left + spot.rect.right) / 2;
        const float y = spot.rect.top + std::min(8.f, (spot.rect.bottom - spot.rect.top) / 4);
        const LPARAM at = MAKELPARAM(int(x * island.Scale()), int(y * island.Scale()));
        SendMessageW(island.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
        SendMessageW(island.Handle(), WM_LBUTTONUP, 0, at);
        clickable = true;
        break;
    }
    check(L"Thumbnail invokes the matching app callback once and folds first", clickable && opened == 1 && app == sample.appId && !island.Expanded());
    check(L"Folding releases both subscriptions", !island.orderHook && !island.outside);
    PumpOrder(800);
    island.SetExpanded(true);
    PumpOrder(800);
    island.surface.Hide();
    check(L"Hidden card releases both subscriptions", !island.orderHook && !island.outside);
    SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    island.QueueOrder();
    check(L"Hidden card queues no repair", !island.orderPosted);
    island.surface.Show();
    PumpOrder(80);
    check(L"Reshown expanded card restores subscriptions and order", island.orderHook && island.outside && Above(island.Handle(), cover));
    island.QueueOrder();
}

void Island::CheckCompactIsland(auto& check, HWND& cover, bool& square, auto& island, auto& sample) {
    sample.appId = L"fixture.island.media";
    island.ProbeMedia(sample, true);
    PumpOrder(800);
    RECT compact{};
    GetWindowRect(island.Handle(), &compact);
    SetWindowPos(cover, HWND_TOPMOST, compact.left, compact.top, compact.right - compact.left, compact.bottom - compact.top,
                 SWP_SHOWWINDOW | SWP_NOACTIVATE);
    PumpOrder(80);
    SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    check(L"Owned visible topmost cover occludes the compact host", cover && Above(cover, island.Handle()));
    island.SetExpanded(true);
    PumpOrder(900);
    RECT expanded{};
    GetWindowRect(island.Handle(), &expanded);
    const bool expectedHost = square ? expanded.left == compact.left && expanded.top == compact.top &&
        expanded.right == compact.right && expanded.bottom > compact.bottom : EqualRect(&compact, &expanded);
    check(L"Expanded host rises above cover with retained or resized bounds", expectedHost && Above(island.Handle(), cover));
    check(L"Expanded island has one order and outside subscription", island.orderHook && island.outside);
    check(L"Expanded island never activates an owned window during animation", !activatedOwnWindow);
    SetWindowPos(island.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    check(L"Expanded island rejects accidental demotion", (GetWindowLongPtrW(island.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    check(L"Cover is established before queued order repair", Above(cover, island.Handle()));
    island.QueueOrder();
    island.QueueOrder();
}

void Island::CheckQueuedOrder(auto& original, auto& check, HWND& cover) {
    for (bool square : {false, true}) {
        Json fixture = original;
        fixture.Set("SquircleIsland", Json::Of(square));
        data::Save(L"settings.json", fixture);
        style::Reload();
        Island island;
        auto sample = MediaCard::Sample();
        CheckCompactIsland(check, cover, square, island, sample);
        MSG queued{};
        bool found = PeekMessageW(&queued, island.Handle(), kOrderMessage, kOrderMessage, PM_REMOVE) != FALSE;
        MSG duplicate{};
        check(L"Repeated requests coalesce into one owned message", found && !PeekMessageW(&duplicate, island.Handle(), kOrderMessage, kOrderMessage, PM_REMOVE));
        const HWND foreground = GetForegroundWindow();
        if (found) {
            DispatchMessageW(&queued);
        }
        check(L"Queued repair raises without focus or geometry changes", Above(island.Handle(), cover) && GetForegroundWindow() == foreground);
        check(L"Expanded scene capture saved", SaveProbeWindow(island.Handle(), DataFolder() + (square ? L"\\island-order-square.png" : L"\\island-order-mac.png")));
        CheckIslandThumbnail(check, cover, island, sample);
        const bool stale = PeekMessageW(&queued, island.Handle(), kOrderMessage, kOrderMessage, PM_REMOVE) != FALSE;
        island.SetExpanded(false);
        SetWindowPos(cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (stale) {
            DispatchMessageW(&queued);
        }
        check(L"Retired queued message cannot raise a folded island", stale && Above(cover, island.Handle()) && !island.orderHook);
    }
}

bool Island::CheckOrder() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) {
        return false;
    }
    activatedOwnWindow = false;
    Json original;
    data::Load(L"settings.json", original);
    const bool reserved = holdsBand;
    holdsBand = false;
    bool passed = true;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.IslandOrderCover";
    type.hbrBackground = static_cast<HBRUSH>(GetStockObject(GRAY_BRUSH));
    RegisterClassW(&type);
    HWND cover = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, type.lpszClassName, L"Owned Island cover", WS_POPUP,
                                  0, 0, 100, 100, nullptr, nullptr, type.hInstance, nullptr);
    CheckQueuedOrder(original, check, cover);
    DestroyWindow(cover);
    holdsBand = reserved;
    check(L"Copied preferences restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned cover/order/lifecycle and actual thumbnail pointer route in both styles; inert app callback, no global input or external app activation")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"island-order.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb
