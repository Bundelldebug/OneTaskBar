#include "activity/Activities.h"
#include "activity/NotificationActivityPolicy.h"
#include "custom/BixbyActivities.h"
#include "custom/SamsungActivities.h"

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

struct NotificationChecks {
    static void CheckNoticeArtwork(auto& check, auto& budsNotice) {
        ResetNotifications();
        Com<IWICBitmapSource> picture;
        wchar_t common[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"ProgramData", common, MAX_PATH)) {
            std::error_code error;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(std::filesystem::path(common) / L"Samsung" / L"SamsungSettings", error)) {
                if (entry.path().filename().wstring().find(L"_BudsBattery.png") == std::wstring::npos) continue;
                Com<IWICBitmapDecoder> decoder;
                Com<IWICBitmapFrameDecode> frame;
                if (SUCCEEDED(Graphics::Instance().Wic()->CreateDecoderFromFilename(entry.path().c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) &&
                    SUCCEEDED(decoder->GetFrame(0, frame.Put()))) {
                    picture = frame.As<IWICBitmapSource>();
                    break;
                }
            }
        }
        if (picture) {
            NotificationFeed::State pictureState;
            pictureState.access = NotificationFeed::Access::Allowed;
            auto withPicture = budsNotice;
            withPicture.picture = picture;
            pictureState.items.push_back(std::move(withPicture));
            ObserveNotifications(pictureState);
            MONITORINFO screen{sizeof(screen)};
            GetMonitorInfoW(style::DockMonitor(), &screen);
            const float top = (screen.rcMonitor.bottom - screen.rcMonitor.top) / (GetDpiForWindow(GetDesktopWindow()) / 96.f) - 260;
            ActivityChips chips([&] { return ActivityChips::Place{true, false, 0, 0, top, 180}; }, [] { return style::DockMonitor(); });
            chips.fixedProbe = true;
            PumpNotifications(250);
            chips.OpenAny(0);
            PumpNotifications(900);
            check(L"Buds picture card captured without a light panel", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-buds-picture-card.png"));
        }
    }

    static void CheckActivityVisibility(auto& check) {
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

    static void CheckSamsungSources(auto& check, auto& k, const char*& setting) {
        check(L"SamsungSource recognizes Quick Share package and executable",
              SamsungSource(L"SAMSUNGELECTRONICSCoLtd.SamsungQuickShare_wyx1vj98g3asy!App", L"", k, setting) && k == Kind::QuickShare &&
                  std::string(setting) == "LiveQuickShare" &&
                  SamsungSource(L"", L"C:\\Program Files\\WindowsApps\\SAMSUNGELECTRONICSCoLtd.SamsungQuickShare_2.4.36.0_x64__wyx1vj98g3asy\\QuickShare.exe", k, setting) &&
                  k == Kind::QuickShare);
        check(L"Samsung Browser Helper stays an ordinary notification (no live activity source)",
              !SamsungSource(L"SAMSUNGELECTRONICSCO.LTD.SamsungAccountPluginforSa_3c1yjt4zspk6g!App", L"", k, setting) &&
                  !SamsungSource(L"", L"C:\\Program Files\\WindowsApps\\SAMSUNGELECTRONICSCO.LTD.SamsungAccountPluginforSa_1.1.9.0_x64__3c1yjt4zspk6g\\Samsung.Browser.Broker\\Samsung.Browser.Broker.exe", k, setting));
        check(L"Bixby is recognised by its package or executable only",
              custom::IsBixbyWindow(L"SAMSUNGELECTRONICSCO.LTD.Bixby_3c1yjt4zspk6g!UWPBixbyClient.App", L"") &&
                  custom::IsBixbyWindow(L"", L"C:\\Program Files\\WindowsApps\\SAMSUNGELECTRONICSCO.LTD.Bixby_6.20.21.0_x64__3c1yjt4zspk6g\\UWPBixbyClient.exe") &&
                  !custom::IsBixbyWindow(L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L"C:\\Windows\\notepad.exe"));
        check(L"SamsungSource rejects unrelated apps", !SamsungSource(L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L"C:\\Windows\\notepad.exe", k, setting));

        const auto idleOp = custom::SamsungOperation(Kind::QuickShare, {{L"Quick Share", -1}, {L"전송 완료", 1.0}});
        const auto activeTransfer = custom::SamsungOperation(Kind::QuickShare, {{L"파일 전송 중", -1}, {L"", 0.45}});
        const auto activeConnect = custom::SamsungOperation(Kind::GalaxyConnect, {{L"Galaxy S26 Ultra에 연결됨", -1}});
        const auto disconnected = custom::SamsungOperation(Kind::GalaxyConnect, {{L"연결 해제됨", -1}});
        check(L"SamsungOperation never fabricates idle or completed activities", !idleOp.active && !disconnected.active);
        check(L"SamsungOperation parses active transfer progress and connection state",
              activeTransfer.active && activeTransfer.progress == 0.45 && activeTransfer.detail.find(L"45%") != std::wstring::npos && activeConnect.active);

        ResetNotifications();
        check(L"BudsConnected publishes a Buds live activity", BudsConnected(L"Galaxy Buds3 Pro", L"왼쪽 90% · 오른쪽 85% · 케이스 60%") && NotificationItems().size() == 1 && NotificationItems().front().kind == Kind::Buds);
        {
            MONITORINFO screen{sizeof(screen)};
            GetMonitorInfoW(style::DockMonitor(), &screen);
            const float top = (screen.rcMonitor.bottom - screen.rcMonitor.top) / (GetDpiForWindow(GetDesktopWindow()) / 96.f) - 150;
            ActivityChips chips([&] { return ActivityChips::Place{true, false, 0, 0, top, 180}; }, [] { return style::DockMonitor(); });
            chips.fixedProbe = true;
            PumpNotifications(250);
            check(L"Buds compact chip captured with real Buds icon", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-buds-compact.png"));
            chips.OpenAny(0);
            PumpNotifications(700);
            check(L"Buds expanded card captured", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-buds-card.png"));
        }
    }

    static void CheckSharedNotifications(auto& check, auto& utcNow, auto& samsungState, auto& budsNotice, auto& connectNotice) {
        NotificationFeed::Item shareNotice;
        shareNotice.id = 103;
        shareNotice.appId = L"SAMSUNGELECTRONICSCoLtd.SamsungQuickShare_wyx1vj98g3asy!App";
        shareNotice.app = L"퀵 쉐어";
        shareNotice.title = L"파일 수신 중";
        shareNotice.body = L"사진 3장 받는 중";
        shareNotice.created = utcNow;
        samsungState.items.push_back(shareNotice);

        NotificationFeed::Item helperNotice;
        helperNotice.id = 104;
        helperNotice.appId = L"SAMSUNGELECTRONICSCO.LTD.SamsungAccountPluginforSa_3c1yjt4zspk6g!App";
        helperNotice.app = L"Samsung Browser Helper";
        helperNotice.title = L"삼성 인터넷 동기화";
        helperNotice.body = L"북마크 동기화 중";
        helperNotice.created = utcNow;
        samsungState.items.push_back(helperNotice);

        ObserveNotifications(samsungState);
        const auto routed = NotificationItems();
        check(L"Buds and Quick Share route into live activities; Galaxy Connect and the browser helper remain ordinary notifications",
              routed.size() == 2 && OwnsNotification(budsNotice) && !OwnsNotification(connectNotice) && OwnsNotification(shareNotice) && !OwnsNotification(helperNotice));
        {
            MONITORINFO screen{sizeof(screen)};
            GetMonitorInfoW(style::DockMonitor(), &screen);
            const float top = (screen.rcMonitor.bottom - screen.rcMonitor.top) / (GetDpiForWindow(GetDesktopWindow()) / 96.f) - 150;
            ActivityChips chips([&] { return ActivityChips::Place{true, false, 0, 0, top, 180}; }, [] { return style::DockMonitor(); });
            chips.fixedProbe = true;
            PumpNotifications(250);
            check(L"Buds and Samsung live activities compact capture saved", SaveProbeWindow(chips.Handle(), DataFolder() + L"\\live-samsung-compact.png"));
        }
        // Samsung Settings' own battery picture (a transparent PNG with dark words) must sit on the card without a light panel.
        {
            CheckNoticeArtwork(check, budsNotice);
        }
        ResetNotifications();
    }

    static void CheckBudsNotifications(auto& check) {
        // Buds connection + Samsung device notices (Galaxy Connect, Quick Share, Samsung Browser Helper).
        {
            FILETIME ftNow{};
            GetSystemTimeAsFileTime(&ftNow);
            const INT64 utcNow = (INT64(ftNow.dwHighDateTime) << 32) | ftNow.dwLowDateTime;

            Kind k = Kind::External;
            const char* setting = nullptr;
            check(L"Galaxy Connect stays an ordinary notification (no live activity source)",
                  !SamsungSource(L"SAMSUNGELECTRONICSCoLtd.SamsungContinuityService_wyx1vj98g3asy!App", L"", k, setting) &&
                      !SamsungSource(L"", L"C:\\Program Files\\WindowsApps\\SAMSUNGELECTRONICSCoLtd.SamsungContinuityService_4.6.1327.0_x64__wyx1vj98g3asy\\GalaxyConnectedExperience\\GalaxyConnectWinUI.exe", k, setting));
            CheckSamsungSources(check, k, setting);

            NotificationFeed::State samsungState;
            samsungState.access = NotificationFeed::Access::Allowed;
            NotificationFeed::Item budsNotice;
            budsNotice.id = 101;
            budsNotice.appId = L"SAMSUNGELECTRONICSCO.LTD.SamsungSettings1.5_3c1yjt4zspk6g!App";
            budsNotice.app = L"Samsung Settings";
            budsNotice.title = L"Galaxy Buds3 Pro";
            budsNotice.body = L"왼쪽 90% · 오른쪽 85%";
            budsNotice.created = utcNow;
            samsungState.items.push_back(budsNotice);

            NotificationFeed::Item connectNotice;
            connectNotice.id = 102;
            connectNotice.appId = L"SAMSUNGELECTRONICSCoLtd.SamsungContinuityService_wyx1vj98g3asy!App";
            connectNotice.app = L"갤럭시 커넥트";
            connectNotice.title = L"저장공간 공유";
            connectNotice.body = L"Galaxy S26 Ultra 연결됨";
            connectNotice.created = utcNow;
            samsungState.items.push_back(connectNotice);

            CheckSharedNotifications(check, utcNow, samsungState, budsNotice, connectNotice);
        }
    }

    static void CheckPendingFeed(auto& check, auto& type) {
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
    }

    static void VerifyFilteredItems(auto& check, auto& state) {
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
            CheckActivityVisibility(check);
        }
        state.items.erase(state.items.begin());
        ObserveNotifications(state);
        check(L"Removed Windows notification retires its activity", NotificationItems().size() == 4);
        state.access = NotificationFeed::Access::Denied;
        ObserveNotifications(state);
        check(L"Denied access releases every notification activity", NotificationItems().empty());
    }

    static void MakeSenderFixture(const LiveNotification& progress, auto& state, UINT32& i) {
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

    static void CheckLiveToast(auto& check) {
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
    }
};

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
    NotificationChecks::CheckLiveToast(check);

    ResetNotifications();
    Probe(false);
    NotificationFeed::State state;
    state.access = NotificationFeed::Access::Allowed;
    for (UINT32 i = 0; i < 5; ++i) {
        NotificationChecks::MakeSenderFixture(progress, state, i);
    }
    NotificationChecks::VerifyFilteredItems(check, state);

    NotificationChecks::CheckBudsNotifications(check);

    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = DefWindowProcW;
    NotificationChecks::CheckPendingFeed(check, type);
    ResetNotifications();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Synthetic unlisted senders, owned app artwork/windows and private directory events; no real notification, consent, source app or clock state changed")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"live-notifications.json", std::ios::binary) << report.Serialize();
    return passed;
}
}  // namespace otb::activity
