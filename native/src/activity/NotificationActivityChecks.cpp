#include "activity/Activities.h"

#include <array>
#include <filesystem>
#include <fstream>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "launcher/ActivityChips.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "system/LiveNotificationWatch.h"
#include "ui/Style.h"

namespace otb::activity {
namespace {
void PumpNotifications(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
Com<IWICBitmapSource> Brand(UINT color) {
    std::array<BYTE, 32 * 32 * 4> bytes{};
    for (size_t i = 0; i < bytes.size(); i += 4) {
        bytes[i] = BYTE(color);
        bytes[i + 1] = BYTE(color >> 8);
        bytes[i + 2] = BYTE(color >> 16);
        bytes[i + 3] = 255;
    }
    Com<IWICBitmap> image;
    Graphics::Instance().Wic()->CreateBitmapFromMemory(32, 32, GUID_WICPixelFormat32bppPBGRA, 128, UINT(bytes.size()), bytes.data(), image.Put());
    return image.As<IWICBitmapSource>();
}
}  // namespace

bool CheckNotifications() {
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
    const auto progress = LiveNotification::Parse(L"<toast><visual><binding template='ToastGeneric'><text>Download</text><progress title='File' value='0.42' status='Downloading'/></binding></visual></toast>");
    check(L"Authored progress accepted without an app whitelist", progress.kind == LiveNotification::Kind::Progress && progress.progress == .42 && progress.status == L"Downloading");
    for (const auto* scenario : {L"alarm", L"reminder", L"incomingCall"}) {
        check(L"Standard ongoing scenario accepted for any sender", LiveNotification::Parse(std::wstring(L"<toast scenario='") + scenario + L"'/>").Ongoing());
    }
    check(L"Ordinary long-duration message stays in notifications", !LiveNotification::Parse(L"<toast duration='long'><visual><binding template='ToastGeneric'><text>Message</text></binding></visual></toast>").Ongoing());
    check(L"Completed progress retires rather than becoming a ghost activity", !LiveNotification::Parse(L"<toast><visual><binding template='ToastGeneric'><progress value='1'/></binding></visual></toast>").Ongoing());
    const auto bound = LiveNotification::Parse(L"<toast><visual><binding template='ToastGeneric'><progress value='{value}' title='{title}' status='{status}'/></binding></visual></toast>");
    check(L"Unavailable data bindings remain indeterminate without token text", bound.Ongoing() && bound.progress < 0 && bound.title.empty() && bound.status.empty());
    check(L"Malformed XML cannot leave a partially accepted activity", !LiveNotification::Parse(L"<toast scenario='alarm'><invalid>").Ongoing());
    check(L"DTD and external entities are prohibited", !LiveNotification::Parse(L"<!DOCTYPE toast [<!ENTITY x SYSTEM 'file:///inert'>]><toast scenario='alarm'/>").Ongoing());
    check(L"Only a toast root can supply live metadata", !LiveNotification::Parse(L"<wrapper><toast scenario='alarm'/></wrapper>").Ongoing());
    check(L"Oversized payload rejected", !LiveNotification::Parse(std::wstring(524289, L'x')).Ongoing());

    ResetNotifications();
    Probe(false);
    NotificationFeed::State state;
    state.access = NotificationFeed::Access::Allowed;
    for (UINT32 i = 0; i < 5; ++i) {
        NotificationFeed::Item item;
        item.id = i + 1;
        item.appId = L"arbitrary.unlisted.application." + std::to_wstring(i);
        item.app = L"Generic sender " + std::to_wstring(i + 1);
        item.title = L"A live task";
        item.body = L"Source-provided status";
        item.live = progress;
        item.liveLogo = Brand(i ? 0x23A4D8 : 0xD53450);
        state.items.push_back(std::move(item));
    }
    ObserveNotifications(state);
    auto items = NotificationItems();
    check(L"All arbitrary senders enter the shared model", items.size() == 5);
    const auto first = items.front().notice;
    ObserveNotifications(state);
    check(L"Unchanged snapshot reuses the exact immutable activity record", NotificationItems().front().notice == first);
    check(L"App logo supplies the actual brand colour", (items.front().accent >> 16) > ((items.front().accent >> 8) & 255));
    check(L"Progress is source-driven and starts no fabricated clock", Text(items.front()) == L"42%" && !items.front().running);
    DismissItem(items.front());
    ObserveNotifications(state);
    check(L"Dismissal hides only the same source revision", NotificationItems().size() == 4);
    state.items.front().live.revision++;
    ObserveNotifications(state);
    check(L"A fresh source update can restore its dismissed activity", NotificationItems().size() == 5);
    const auto cachedArt = NotificationItems().front().artwork;
    state.items[0].live.progress = .63;
    state.items[0].live.revision++;
    ObserveNotifications(state);
    check(L"Data-only progress update keeps identity and changes the value", Key(NotificationItems().front()) == Key(items.front()) && Text(NotificationItems().front()) == L"63%");

    check(L"Progress-only update retains its device artwork cache", NotificationItems().front().artwork == cachedArt);

    {
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(style::DockMonitor(), &screen);
        const float top = (screen.rcMonitor.bottom - screen.rcMonitor.top) / (GetDpiForWindow(GetDesktopWindow()) / 96.f) - 150;
        ActivityChips chips([&] { return ActivityChips::Place{true, false, 0, 0, top, 180}; }, [] { return style::DockMonitor(); });
        chips.fixedProbe = true;
        PumpNotifications(250);
        check(L"Visible activities expose an overflow target for the rest", chips.Ordered().size() == 5 && chips.chips.size() == 3 && chips.overflowCount == 3);
        check(L"Brand-coloured compact scene captured", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-notifications-compact.png"));
        chips.OpenAny(4);
        PumpNotifications(1000);
        check(L"A hidden activity can be selected and opened", chips.open >= 0 && chips.items[size_t(chips.open)].notice->id == 5 && chips.openKey == Key(chips.items[size_t(chips.open)]));
        check(L"Expanded generic card captured", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-notifications-card.png"));
        const auto selected = chips.openKey;
        chips.Tick();
        check(L"Clock refresh preserves the selected generic identity", chips.open >= 0 && chips.openKey == selected && Key(chips.items[size_t(chips.open)]) == selected);
        int opened = 0;
        chips.probeOpen = [&](const Item& item) { if ((chips.open < 0 || chips.folding) && item.notice && item.notice->id == 5) ++opened; };
        for (const auto& spot : chips.spots) {
            if (spot.id != ActivityChips::kOpen) continue;
            const auto at = MAKELPARAM(int((spot.rect.left + spot.rect.right) / 2 * chips.surface->Scale()), int((spot.rect.top + spot.rect.bottom) / 2 * chips.surface->Scale()));
            SendMessageW(chips.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
            SendMessageW(chips.Handle(), WM_LBUTTONUP, 0, at);
            break;
        }
        check(L"Generic open button routes its own source while folding", opened == 1 && (chips.open < 0 || chips.folding));
        PumpNotifications(700);
        check(L"Generic open action completes its animated fold", chips.open < 0);
    }
    state.items.erase(state.items.begin());
    ObserveNotifications(state);
    check(L"Removed Windows notification retires its activity", NotificationItems().size() == 4);
    state.access = NotificationFeed::Access::Denied;
    ObserveNotifications(state);
    check(L"Denied access releases every notification activity", NotificationItems().empty());

    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = DefWindowProcW;
    type.lpszClassName = L"OneTaskBar.LiveFileFixture";
    RegisterClassW(&type);
    HWND target = CreateWindowW(type.lpszClassName, L"Owned live feed", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    const auto folder = std::filesystem::path(DataFolder()) / L"live-watch-fixture";
    std::filesystem::create_directories(folder);
    auto pending = [&] {
        MSG message{};
        return PeekMessageW(&message, target, NotificationFeed::kNotificationMessage, NotificationFeed::kNotificationMessage, PM_REMOVE) != FALSE;
    };
    auto wait = [&] {
        for (int i = 0; i < 150; ++i) {
            if (pending()) return true;
            Sleep(10);
        }
        return false;
    };
    {
        LiveNotificationWatch watcher(target, folder.wstring());
        std::ofstream(folder / L"wpndatabase.db") << "private fixture";
        Sleep(160);
        check(L"Inactive provider owns no directory-driven refresh", !pending());
        watcher.SetActive(true);
        Sleep(180);
        std::ofstream(folder / L"wpndatabase.db-shm") << "reader traffic";
        Sleep(250);
        check(L"SQLite SHM reader traffic cannot create a feedback loop", !pending());
        std::ofstream(folder / L"wpndatabase.db-wal") << "progress update";
        check(L"WAL progress updates post one owned refresh without polling", wait());
        watcher.SetActive(false);
        Sleep(180);
        while (pending()) {}
        std::ofstream(folder / L"wpndatabase.db-wal", std::ios::app) << "retired";
        Sleep(200);
        check(L"Retired live source stops directory refreshes", !pending());
    }
    DestroyWindow(target);
    ResetNotifications();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Synthetic unlisted senders, owned app artwork/windows and private directory events; no real notification, consent, source app or clock state changed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"live-notifications.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb::activity
