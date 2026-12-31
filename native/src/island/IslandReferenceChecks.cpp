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
#include "gfx/ProbeScreen.h"

namespace otb {
namespace {
unsigned excludedInput = 0;
void PumpReference(DWORD duration) {
    const auto end = GetTickCount64() + duration;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            // Own input checks use synchronous SendMessage; physical queued input cannot steer the synthetic scene.
            if ((message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST) ||
                (message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) ||
                (message.message >= WM_POINTERUPDATE && message.message <= WM_POINTERLEAVE) || message.message == WM_TOUCH) {
                ++excludedInput;
                continue;
            }
            DispatchMessageW(&message);
        }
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

void Island::CheckBookSymbol(auto& check, auto& view) {
    // Render the production level bar with synthetic friendly names; do not change this PC's endpoint or volume.
    auto symbol = [&](const wchar_t* device, bool muted, bool light, const wchar_t* file) {
        view.deckDevice = device;
        if (light) view.ShowBrightness(72);
        else view.ShowVolume(72, muted);
        view.Render();
        PumpReference(80);
        POINT origin{};
        ClientToScreen(view.Handle(), &origin);
        const float x = view.current.left + 23, y = (view.current.top + view.current.bottom) / 2;
        HDC screen = probe_screen::Read();
        HDC memory = CreateCompatibleDC(screen);
        const int size = int(24 * view.Scale());
        HBITMAP bitmap = CreateCompatibleBitmap(screen, size, size);
        const auto old = SelectObject(memory, bitmap);
        BitBlt(memory, 0, 0, size, size, screen, origin.x + LONG((x - 12) * view.Scale()), origin.y + LONG((y - 12) * view.Scale()), SRCCOPY);
        std::vector<COLORREF> pixels;
        for (int dy = 0; dy < size; ++dy) for (int dx = 0; dx < size; ++dx)
            pixels.push_back(GetPixel(memory, dx, dy));
        SelectObject(memory, old);
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        SaveProbeWindow(view.Handle(), DataFolder() + L"\\" + file + L".png");
        return pixels;
    };
    const auto internal = symbol(L"Galaxy Book internal speakers", false, false, L"island-volume-internal");
    const auto pebble = symbol(L"Creative Pebble V3", false, false, L"island-volume-pebble");
    const auto airpods = symbol(L"AirPods Pro", false, false, L"island-volume-airpods");
    const auto muted = symbol(L"AirPods Pro", true, false, L"island-volume-airpods-muted");
    check(L"Level bar renders distinct actual speaker and earbud silhouettes", internal != pebble && pebble != airpods && internal != airpods);
    check(L"Muted level bar retains its device with a slash", muted != airpods && muted != internal);
    const auto lightInternal = symbol(L"Galaxy Book internal speakers", false, true, L"island-brightness");
    const auto lightExternal = symbol(L"AirPods Pro", false, true, L"island-brightness-external");
    check(L"Brightness symbol remains independent of audio output", lightInternal == lightExternal);
}

void Island::CheckDeckCaching(auto& check, auto& fixture, auto& view, RECT& window, const float& scale, auto& tap) {
    view.Render();
    PumpReference(80);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-media-short.png");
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
}

void Island::MakeNotificationRow(auto& notifications, UINT& i) {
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

bool Island::CheckCardOrigin(auto& view) {
    POINT origin{};
    ClientToScreen(view.Handle(), &origin);
    const auto box = view.current;
    HDC screen = probe_screen::Read();
    bool black = true;
    for (int x : {-15, 0, 15}) for (int y : {-6, 0, 6}) {
        const auto pixel = GetPixel(screen, origin.x + LONG(((box.left + box.right) / 2 + x) * view.Scale()),
                                   origin.y + LONG(((box.top + box.bottom) / 2 + y) * view.Scale()));
        black = black && GetRValue(pixel) < 12 && GetGValue(pixel) < 12 && GetBValue(pixel) < 12;
    }
    ReleaseDC(nullptr, screen);
    return black;
}

void Island::CheckClockHold(auto& check, auto& view, auto& opened, auto& timer, auto& cameraIsBlack, auto& point) {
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
    check(L"Only compact media widens to180DIP", std::abs(view.current.right - view.current.left - 180) < 1 && std::abs(view.TargetShape(Content{Kind::Compact, 0, false, timer}).right - view.TargetShape(Content{Kind::Compact, 0, false, timer}).left - 124) < 1);
    check(L"Scrolling media cannot cover the central camera", cameraIsBlack());
    const auto wings = view.CompactWings(view.current);
    check(L"Camera wings have equal width and mirrored offsets", std::abs(wings[0].right - wings[0].left - wings[1].right + wings[1].left) < .01f &&
          std::abs(wings[0].left + wings[1].right - view.current.left - view.current.right) < .01f &&
          std::abs(wings[0].right + wings[1].left - view.current.left - view.current.right) < .01f);
    const auto rightMask = view.compactMask.Get();
    view.Render();
    check(L"Feather mask reuses its device resource", rightMask && rightMask == view.compactMask.Get());
    view.pillTitle.Rest();
    view.Render();
    check(L"A resting long title starts whole and fades only where it goes on", view.pillTitle.Before() == 0 && view.pillTitle.After() > 0);
    PumpReference(60);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-media-pill.png");
    PumpReference(1700);
    view.Render();
    check(L"and fades at its start once it has moved", view.pillTitle.Before() > 0);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-media-moved.png");
    view.media.title = L"Music";
}

bool Island::FinishReferenceReport(bool& passed, auto& checks, auto& original, const bool& oldBand) {
    activity::Probe(false);
    activity::ResetNotifications();
    holdsBand = oldBand;
    data::Save(L"settings.json", original);
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("excludedQueuedInput", Json::Of(double(excludedInput)));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Owned input messages and synthetic clocks/generic senders/media; app and transport callbacks inert, no real audio/clock/notification mutation")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"island-reference-checks.json") << report.Serialize();
    return passed;
}

void Island::CheckClockHit(auto& check, auto& view, RECT& window, const float& scale, auto& tap) {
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
    PumpReference(80);
}

void Island::CheckCompactSwipe(auto& check, auto& view, auto& timer, auto& point) {
    const auto center = point((view.current.left + view.current.right) / 2, (view.current.top + view.current.bottom) / 2);
    const auto swipe = point((view.current.left + view.current.right) / 2 - 40, (view.current.top + view.current.bottom) / 2);
    SendMessageW(view.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, center);
    SendMessageW(view.Handle(), WM_MOUSEMOVE, MK_LBUTTON, swipe);
    SendMessageW(view.Handle(), WM_LBUTTONUP, 0, swipe);
    PumpReference(500);
    check(L"Compact swipe selects next source without expanding", view.content.kind == Kind::Compact && view.content.source == Source::Stopwatch);
    view.SelectSource(timer, true);
    PumpReference(80);
}

bool Island::CheckItemBounds(auto& view, int& id) {
    for (const auto& spot : view.spots) {
        if (spot.id != id) continue;
        const auto box = spot.rect;
        view.Press((box.left + box.right) / 2, (box.top + box.bottom) / 2);
        return true;
    }
    return false;
}

void Island::SetNotificationAccess(auto& notifications) {
    notifications.access = NotificationFeed::Access::Allowed;
    for (UINT i = 1; i <= 2; ++i) {
        MakeNotificationRow(notifications, i);
    }
    activity::ObserveNotifications(notifications);
}

void Island::CheckRetiredSender(auto& check, auto& notifications, auto& view, RECT& window, const float& scale,
    auto& selected) {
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
}

void Island::PopulateNotifications(auto& notifications, auto& view) {
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-generic.png");
    notifications.items[1].live.progress = .72;
    notifications.items[1].live.revision++;
    activity::ObserveNotifications(notifications);
    PumpReference(250);
}

void Island::VerifyIslandOrder(auto& check, auto& view, auto& timer) {
    view.SelectSource(timer, false);
    PumpReference(700);
    check(L"Clock, distinct generic senders and media all have separate sources", view.Ordered().size() == 5 &&
          view.Ordered()[2].kind == Source::External && view.Ordered()[3].kind == Source::External && view.Ordered()[2] != view.Ordered()[3]);
    check(L"Reference compact capsule keeps 124 by 30 DIPs", std::abs(view.current.right - view.current.left - 124) < 1 && std::abs(view.current.bottom - view.current.top - 30) < 1);
}

void Island::CheckCompactHost(auto& check, auto& fixture, auto& notifications, auto& view, auto& opened,
    int& commands, auto& command, auto& timer, auto& cameraIsBlack, RECT& window) {
    check(L"Compact host retires expanded transparent canvas", window.bottom <= 42 * view.Scale());
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-reference-timer-pill.png");
    const float scale = view.Scale();
    auto point = [&](float x, float y) { return MAKELPARAM(int(x * scale), int(y * scale)); };
    CheckCompactSwipe(check, view, timer, point);
    check(L"Deck opening shows an intermediate spring frame", FrameClock::Instance().Running(&view) && view.current.bottom > view.from.bottom + 5 && view.current.bottom < view.to.bottom - 5);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-opening-080.png");
    PumpReference(120);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-opening-200.png");
    PumpReference(500);
    view.SetExpanded(false);
    PumpReference(80);
    check(L"Folding shape is still between card and pill", view.current.bottom > view.to.bottom + 5);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-folding-080.png");
    PumpReference(100);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-folding-180.png");
    PumpReference(700);
    view.SetExpanded(true);
    PumpReference(800);
    auto tap = [&](int id) {
        if (CheckItemBounds(view, id)) return true;
        return false;
    };
    check(L"Clock deck retains two overlapping source headers", view.DeckHeaders() == 2 && view.MainCardBox(view.current).top - view.current.top == 60);
    check(L"Reference Clock exposes pause directly", tap(kClockToggle) && commands == 1 && command == activity::Control::Toggle);
    check(L"Reference Clock cancel is a reset command", tap(kClockReset) && commands == 2 && command == activity::Control::Reset);
    CheckClockHit(check, view, window, scale, tap);
    check(L"Expanded source exchange retains the departing card during motion", FrameClock::Instance().Running(&view) && view.before.kind == Kind::Card && view.before.source != view.content.source && view.contentAge < .3);
    SaveProbeWindow(view.Handle(), DataFolder() + L"\\island-exchange-080.png");
    PumpReference(600);
    view.SelectSource(view.Ordered()[3], true);
    PumpReference(600);
    const auto selected = view.content.source;
    check(L"Second generic sender cannot resolve to Clock or another sender", view.Activity(selected) && view.Activity(selected)->notice && view.Activity(selected)->notice->id == 2);
    PopulateNotifications(notifications, view);
    check(L"Progress update preserves selected sender identity", view.content.source == selected && activity::Text(*view.Activity(selected)) == L"72%");
    check(L"Generic app-open routes its own sender", tap(kOpen) && opened.size() == 1 && opened.back() == notifications.items[1].appId);
    CheckClockHold(check, view, opened, timer, cameraIsBlack, point);
    CheckDeckCaching(check, fixture, view, window, scale, tap);
    CheckRetiredSender(check, notifications, view, window, scale, selected);
    view.SelectSource(timer, true);
    check(L"Disabled animations settle the new Clock geometry", !FrameClock::Instance().Running(&view) && view.current.bottom == view.to.bottom);
    view.SetExpanded(false);
    check(L"Disabled collapse settles directly", !view.Expanded() && !FrameClock::Instance().Running(&view));
    CheckBookSymbol(check, view);
}

bool Island::ExerciseIslandFixture(bool& passed, auto& checks, auto& check) {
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
    SetNotificationAccess(notifications);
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
        VerifyIslandOrder(check, view, timer);
        auto cameraIsBlack = [&] {
            return CheckCardOrigin(view);
        };
        check(L"Clock leaves the central camera area black", cameraIsBlack());
        RECT window{};
        GetClientRect(view.Handle(), &window);
        CheckCompactHost(check, fixture, notifications, view, opened, commands, command, timer, cameraIsBlack, window);
    }
    return FinishReferenceReport(passed, checks, original, oldBand);
}

bool Island::CheckReference() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool passed = true;
    excludedInput = 0;
    Json checks = Json::Array();
    auto check = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    return ExerciseIslandFixture(passed, checks, check);
}
}  // namespace otb
