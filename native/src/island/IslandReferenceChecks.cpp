#include "island/Island.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "launcher/ActivityOrigin.h"
#include "PanelProbe.h"
#include "shell/DataStore.h"
#include "ui/LiveActivityView.h"
#include "ui/MediaCard.h"
#include "ui/Style.h"
#include "ui/Loc.h"

namespace otb {
namespace {
void PumpReference(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(4);
    } while (GetTickCount64() < end);
}
Com<IWICBitmapSource> ReferenceLogo(UINT color) {
    std::array<BYTE, 32 * 32 * 4> bytes{};
    for (size_t i = 0; i < bytes.size(); i += 4) {
        bytes[i] = BYTE(color);
        bytes[i + 1] = BYTE(color >> 8);
        bytes[i + 2] = BYTE(color >> 16);
        bytes[i + 3] = 255;
    }
    Com<IWICBitmap> bitmap;
    Graphics::Instance().Wic()->CreateBitmapFromMemory(32, 32, GUID_WICPixelFormat32bppPBGRA, 128, UINT(bytes.size()), bytes.data(), bitmap.Put());
    return bitmap.As<IWICBitmapSource>();
}
}  // namespace

bool Island::CheckReference() {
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
    Json original;
    data::Load(L"settings.json", original);
    auto fixture = original;
    fixture.Set("SquircleIsland", Json::Of(true));
    fixture.Set("Animations", Json::Of(true));
    data::Save(L"settings.json", fixture);
    style::Reload();
    const bool oldBand = holdsBand;
    holdsBand = false;
    activity::Probe(true);
    NotificationFeed::State notifications;
    notifications.access = NotificationFeed::Access::Allowed;
    for (UINT i = 1; i <= 2; ++i) {
        NotificationFeed::Item row;
        row.id = i;
        row.appId = L"org.example.ongoing!" + std::to_wstring(i);
        row.app = L"Example " + std::to_wstring(i);
        row.title = L"Ongoing activity " + std::to_wstring(i);
        row.body = L"Fixture only";
        row.live = LiveNotification::Parse(L"<toast><visual><binding template='ToastGeneric'><progress value='0.4' status='Working'/></binding></visual></toast>");
        row.liveLogo = ReferenceLogo(i == 1 ? 0x246BD3 : 0xE07024);
        notifications.items.push_back(std::move(row));
    }
    activity::ObserveNotifications(notifications);
    {
        Island view;
        view.ProbeMedia(MediaCard::Sample(), true);
        view.probeActivities = true;
        view.activities = activity::List();
        std::vector<std::wstring> opened;
        view.probeOpenMedia = [&](const auto& app) { opened.push_back(app); };
        int commands = 0;
        activity::Control command = activity::Control::Lap;
        view.probeClock = [&](const auto&, auto action) { ++commands; command = action; };
        const auto timer = ItemSource(view.activities.front());
        view.SelectSource(timer, false);
        PumpReference(700);
        check(L"Clock, distinct generic senders and media all have separate sources", view.Ordered().size() == 5 &&
              view.Ordered()[2].kind == Source::External && view.Ordered()[3].kind == Source::External && view.Ordered()[2] != view.Ordered()[3]);
        check(L"Reference compact capsule keeps 124 by 30 DIPs", std::abs(view.current.right - view.current.left - 124) < 1 && std::abs(view.current.bottom - view.current.top - 30) < 1);
        RECT window{};
        GetClientRect(view.Handle(), &window);
        check(L"Compact host retires expanded transparent canvas", window.bottom <= 42 * view.Scale());
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-timer-pill.png");
        const float scale = view.Scale();
        auto point = [&](float x, float y) { return MAKELPARAM(int(x * scale), int(y * scale)); };
        const auto center = point((view.current.left + view.current.right) / 2, (view.current.top + view.current.bottom) / 2);
        const auto swipe = point((view.current.left + view.current.right) / 2 - 40, (view.current.top + view.current.bottom) / 2);
        SendMessageW(view.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, center);
        SendMessageW(view.Handle(), WM_MOUSEMOVE, MK_LBUTTON, swipe);
        SendMessageW(view.Handle(), WM_LBUTTONUP, 0, swipe);
        PumpReference(500);
        check(L"Compact swipe selects next source without expanding", view.content.kind == Kind::Compact && view.content.source == Source::Stopwatch);
        view.SelectSource(timer, true);
        PumpReference(700);
        auto tap = [&](int id) {
            for (const auto& spot : view.spots) {
                if (spot.id != id) continue;
                const auto box = spot.rect;
                view.Press((box.left + box.right) / 2, (box.top + box.bottom) / 2);
                return true;
            }
            return false;
        };
        check(L"Clock deck retains two overlapping source headers", view.DeckHeaders() == 2 && view.MainCardBox(view.current).top - view.current.top == 60);
        check(L"Reference Clock exposes pause directly", tap(kClockToggle) && commands == 1 && command == activity::Control::Toggle);
        check(L"Reference Clock cancel is a reset command", tap(kClockReset) && commands == 2 && command == activity::Control::Reset);
        bool appButton = false;
        for (const auto& spot : view.spots) appButton = appButton || spot.id == kOpen;
        check(L"Clock body no longer has an app-open button", !appButton);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-clock-deck.png");
        RECT flight{};
        GetWindowRect(view.Handle(), &window);
        const auto clockBox = view.MainCardBox(view.to);
        check(L"Clock flight lands on its front card rather than the deck", view.ClockFlightTarget(MonitorFromWindow(view.Handle(), MONITOR_DEFAULTTONEAREST), flight) &&
              std::abs(flight.top - window.top - clockBox.top * scale) < 2);
        Source header;
        for (const auto& spot : view.spots) if (spot.id == kSourcePick) { header = spot.source; break; }
        check(L"Exposed header promotes that exact activity", tap(kSourcePick) && view.content.source == header && view.Expanded());
        PumpReference(600);
        view.SelectSource(view.Ordered()[3], true);
        PumpReference(600);
        const auto selected = view.content.source;
        check(L"Second generic sender cannot resolve to Clock or another sender", view.Activity(selected) && view.Activity(selected)->notice && view.Activity(selected)->notice->id == 2);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-generic.png");
        notifications.items[1].live.progress = .72;
        notifications.items[1].live.revision++;
        activity::ObserveNotifications(notifications);
        PumpReference(250);
        check(L"Progress update preserves selected sender identity", view.content.source == selected && activity::Text(*view.Activity(selected)) == L"72%");
        check(L"Generic app-open routes its own sender", tap(kOpen) && opened.size() == 1 && opened.back() == notifications.items[1].appId);
        PumpReference(600);
        view.SelectSource(timer, true);
        PumpReference(600);
        const auto front = view.MainCardBox(view.current);
        const auto hold = point(front.left + 58, front.top + 20);
        SendMessageW(view.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, hold);
        PumpReference(620);
        SendMessageW(view.Handle(), WM_LBUTTONUP, 0, hold);
        check(L"Clock long press opens once and release does not re-expand", opened.size() == 2 && opened.back() == L"Microsoft.WindowsAlarms_8wekyb3d8bbwe!App" && !view.Expanded());
        view.SelectSource(Source::Media, false);
        PumpReference(600);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-media-pill.png");
        view.SetExpanded(true);
        PumpReference(650);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-media-deck.png");
        const auto firstLayout = view.deckText[0].layout.Get(), secondLayout = view.deckText[1].layout.Get();
        view.Render();
        view.Render();
        check(L"Unchanged deck header text reuses DirectWrite layouts", firstLayout && secondLayout && firstLayout == view.deckText[0].layout.Get() && secondLayout == view.deckText[1].layout.Get());
        auto language = fixture;
        language.Set("Language", Json::Of(std::wstring(L"en")));
        loc::Reload(language);
        view.Render();
        check(L"Header cache follows interface locale changes", view.deckText[0].locale == L"en-US");
        language.Set("Language", Json::Of(std::wstring(L"ko")));
        loc::Reload(language);
        view.Render();
        check(L"Windows null user-default locale is a valid cache key", view.deckText[0].locale.empty() && view.deckText[0].layout);
        loc::Reload(fixture);
        const auto previousOutput = openOutput;
        RECT output{};
        Bud lease;
        openOutput = [&](const Bud& bud) { output = bud.source; lease = bud; bud.take(1); };
        check(L"Media output key remains operable in front of the deck", tap(kOutput) && !IsRectEmpty(&output));
        GetWindowRect(view.Handle(), &window);
        const auto mediaBox = view.MainCardBox(view.current);
        check(L"Output origin is the media card rather than all deck headers", std::abs(output.top - window.top - mediaBox.top * scale) < 2);
        if (lease.release) lease.release();
        openOutput = previousOutput;
        std::set<std::wstring> sources;
        for (size_t i = 0; i < view.Ordered().size(); ++i) {
            sources.insert(std::to_wstring(int(view.content.source)) + view.content.source.Key());
            view.StepDeck(1);
        }
        check(L"Deck cycling reaches every source beyond three chips", sources.size() == 5);
        view.SelectSource(selected, true);
        notifications.items.erase(notifications.items.begin() + 1);
        activity::ObserveNotifications(notifications);
        PumpReference(700);
        check(L"Retired sender cannot remain an actionable card", !view.Present(selected) && view.content.source != selected);
        GetClientRect(view.Handle(), &window);
        check(L"Collapse releases the expanded host again", !view.Expanded() && window.bottom <= 42 * scale);
        data::SetPreference("Animations", false);
        style::Reload();
        view.Refresh();
        view.SelectSource(timer, true);
        check(L"Disabled animations settle the new Clock geometry", !FrameClock::Instance().Running(&view) && view.current.bottom == view.to.bottom);
        view.SetExpanded(false);
        check(L"Disabled collapse settles directly", !view.Expanded() && !FrameClock::Instance().Running(&view));
    }
    activity::Probe(false);
    activity::ResetNotifications();
    holdsBand = oldBand;
    data::Save(L"settings.json", original);
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned input messages and synthetic clocks/generic senders/media; app and transport callbacks inert, no real audio/clock/notification mutation")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"island-reference-checks.json") << report.Serialize();
    return passed;
}
}  // namespace otb
