#include "custom/MaximizedArea.h"
#include "gfx/Colours.h"
#include "island/Island.h"
#include "launcher/ActivityOrigin.h"

#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "core/RustFeatures.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/FrameTimer.h"
#include "island/IslandParts.h"
#include "launcher/ActivityChips.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "ui/Style.h"
#include "ui/LiveActivityView.h"
#include "ui/MediaCard.h"
#include "ui/FileDrop.h"
#include "activity/OrielActivities.h"

namespace otb {

using namespace island;

namespace {
constexpr UINT kCollapseMessage = WM_APP + 51;
constexpr UINT kBandMessage = WM_APP + 152;
Island* hooked = nullptr;

D2D1_RECT_F Mix(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float k) {
    return D2D1::RectF(a.left + (b.left - a.left) * k, a.top + (b.top - a.top) * k, a.right + (b.right - a.right) * k,
                       a.bottom + (b.bottom - a.bottom) * k);
}

D2D1_RECT_F Union(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return D2D1::RectF(std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom));
}

int BatteryPercent() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || status.BatteryLifePercent > 100) return -1;
    return status.BatteryLifePercent;
}

float Smooth(double t) {
    float k = float(std::clamp(t, 0.0, 1.0));
    return k * k * (3 - 2 * k);
}
}  // namespace

Island::Island() : surface(L"One TaskBar · island", false, true) {
    spring.omega = 34;
    spring.damping = .86;
    spring.Reset(1);
    {
        const auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
        headlinePoster = settings["NowBarLargeCover"].Bool(false);
        pilled = settings["IslandPill"].Bool(false);
        squircled = !pilled && settings["SquircleIsland"].Bool(false);
    }
    PlaceHost();
    current = from = to = TargetShape(content);
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    surface.SetInputArea(current);
    surface.Show();
    audio.reset(new AudioWatcher(surface.Handle()));
    session.reset(new MediaSession(surface.Handle()));
    activity::Watch(surface.Handle());
    // Oriel: files dropped on the pill are kept in the stash.
    file_drop::Accept(surface.Handle(), [](const std::vector<std::wstring>& paths) { activity::oriel::StashAdd(paths); });
    activities = activity::List();
    power = RegisterPowerSettingNotification(surface.Handle(), &GUID_ACDC_POWER_SOURCE, DEVICE_NOTIFY_WINDOW_HANDLE);
    Render();
    Rearrange();
    ArmMinute();
    Band(true);
    WatchSafeArea(true);
    RefreshSafeArea();
}

void Island::Band(bool on) {
    APPBARDATA data{sizeof(data)};
    data.hWnd = surface.Handle();
    if (!on || !holdsBand || style::dexStyle || Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["TopStatusBar"].Bool(false)) {
        if (banded) SHAppBarMessage(ABM_REMOVE, &data);
        custom::maxarea::Released(data.hWnd);
        banded = false;
        return;
    }
    data.uCallbackMessage = kBandMessage;
    // Fails harmlessly when already registered; registers again after Explorer restarted.
    banded = SHAppBarMessage(ABM_NEW, &data) || banded;
    if (!banded) return;
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    data.uEdge = ABE_TOP;
    const int band = int(SafeAreaHeight() * surface.Scale() + .5f);
    data.rc = RECT{info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right, info.rcMonitor.top + band};
    SHAppBarMessage(ABM_QUERYPOS, &data);
    data.rc.bottom = data.rc.top + band;
    if (SHAppBarMessage(ABM_SETPOS,&data)) custom::maxarea::Approved(data.hWnd,MonitorFromRect(&info.rcMonitor,MONITOR_DEFAULTTONULL),data.uEdge,data.rc);
    else custom::maxarea::Released(data.hWnd);
}

Island::~Island() {
    headlinePlayer.Stop(surface.Handle());
    file_drop::Forget(surface.Handle());
    WatchSafeArea(false);
    safeCurtain.reset();
    outputOrigin.reset();
    CancelHold();
    WatchOrder(false);
    Band(false);
    FrameClock::Instance().Stop(this);
    activity::Unwatch(surface.Handle());
    WatchOutside(false);
    if (power) UnregisterPowerSettingNotification(power);
    session.reset();
}

void Island::PlaceHost() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    // The pill's day opens below it, taller than the cards.
    const float wanted = squircled ? std::max({36.f, current.bottom + 2, to.bottom + 2}) : pilled ? std::max(kHostHeight, DashboardHeight() + 24) : kHostHeight;
    int width = int((squircled ? 416.f : kHostWidth) * scale + .5f), height = int(std::ceil(wanted * scale));
    int x = info.rcMonitor.left + (info.rcMonitor.right - info.rcMonitor.left - width) / 2;
    RECT old{};
    GetWindowRect(surface.Handle(), &old);
    if (old.left != x || old.top != info.rcMonitor.top || old.right - old.left != width || old.bottom - old.top != height)
        surface.Place(x, info.rcMonitor.top, width, height);
}

Island::Content Island::Resting() const {
    Content resting;
    auto list = Sources();
    if (!list.empty()) {
        resting.kind = Kind::Compact;
        resting.source = list.front();
    }
    return resting;
}

D2D1_RECT_F Island::TargetShape(const Content& of) const {
    if (pilled) return PillTarget(of);
    if (squircled) return SquircleTarget(of);
    float width = kIdleWidth, height = kHeight;
    switch (of.kind) {
    case Kind::Idle:
        break;
    case Kind::Compact:
        width = kCompactWidth;
        break;
    case Kind::Volume:
    case Kind::Charge:
        width = kLevelWidth;
        height = kLevelHeight;
        break;
    case Kind::Card:
        width = kCardWidth;
        height = of.source == Source::Media ? kMediaCardHeight : kActivityCardHeight;
        if (const auto* item = Activity(of.source); item && activity::Live(item->kind)) height = 144;
        break;
    case Kind::Notice:
    case Kind::Dashboard:
        width = kNoticeWidth;
        height = kNoticeHeight;
        break;
    }
    float left = (kHostWidth - width) / 2;
    const float top = of.kind == Kind::Idle || of.kind == Kind::Compact ? std::max(1.f, (SafeAreaHeight() - height) / 2) : kTopInset;
    return D2D1::RectF(left, top, left + width, top + height);
}

D2D1_RECT_F Island::Satellite(const D2D1_RECT_F& pill, size_t index, float grown) const {
    // From inside the pill's end out to its place beside it, growing.
    float size = kHeight * (.5f + .5f * grown), middle = (pill.top + pill.bottom) / 2;
    float out = (kHeight + kSatelliteGap) * grown - kHeight / 2;  // from inside the end to beside it
    float x = index == 0 ? pill.right + out : pill.left - out;
    return D2D1::RectF(x - size / 2, middle - size / 2, x + size / 2, middle + size / 2);
}

D2D1_RECT_F Island::Covered(const D2D1_RECT_F& shape) const {
    D2D1_RECT_F area = shape;
    if (content.kind == Kind::Compact) {
        if (squircled) {
            area.left -= 9;
            area.right += 9;
        } else {
            for (size_t i = 0; i < neighbours.size(); ++i) area = Union(area, Satellite(to, i, 1));
        }
    }
    return area;
}

bool Island::FlightTarget(HMONITOR on, RECT& rect) const {
    if (content.kind != Kind::Compact || content.source != Source::Media || !IsWindowVisible(surface.Handle())) {
        if (GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
            Log("flight-target", "kind=" + std::to_string(int(content.kind)) + " source=" + std::to_string(int(content.source)) +
                " visible=" + std::to_string(IsWindowVisible(surface.Handle()) != FALSE));
        return false;
    }
    if (on && MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST) != on) return false;
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    float scale = surface.Scale();
    D2D1_RECT_F shape = TargetShape(content);
    rect.left = window.left + LONG(shape.left * scale + .5f);
    rect.top = window.top + LONG(shape.top * scale + .5f);
    rect.right = window.left + LONG(shape.right * scale + .5f);
    rect.bottom = window.top + LONG(shape.bottom * scale + .5f);
    return true;
}

bool Island::ClockFlightTarget(HMONITOR on, RECT& rect) const {
    if (content.source != Source::Timer && content.source != Source::Stopwatch) return false;
    return ActivityFlightTarget(on, rect, content.source.Key());
}
bool Island::ActivityFlightTarget(HMONITOR on, RECT& rect, const std::wstring& key) const {
    if ((content.kind != Kind::Compact && content.kind != Kind::Card) || content.source.Key() != key ||
        !IsWindowVisible(surface.Handle())) return false;
    if (on && MonitorFromWindow(surface.Handle(), MONITOR_DEFAULTTONEAREST) != on) return false;
    RECT window{};
    GetWindowRect(surface.Handle(), &window);
    const float scale = surface.Scale();
    const auto outline = TargetShape(content);
    const auto box = squircled && content.kind == Kind::Card ? MainCardBox(outline) : outline;
    rect = RECT{window.left + LONG(box.left * scale), window.top + LONG(box.top * scale),
                window.left + LONG(box.right * scale), window.top + LONG(box.bottom * scale)};
    return true;
}

void Island::Refresh() {
    const auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    headlinePoster = settings["NowBarLargeCover"].Bool(false);
    const bool pill = settings["IslandPill"].Bool(false);
    bool wanted = !pill && settings["SquircleIsland"].Bool(false);
    if (wanted != squircled || pill != pilled) {
        if (content.kind == Kind::Dashboard) ShowDashboard(false);
        SetExpanded(false);
        squircled = wanted;
        pilled = pill;
        ArmMinute();
        before = Content{};
        swapDirection = 0;
        FrameClock::Instance().Stop(this);
        current = from = to = TargetShape(content);
        contentAge = neighbourAge = 10;
        surface.SetInputArea(Covered(to));
    }
    current = from = to = TargetShape(content);
    surface.SetInputArea(Covered(to));
    UpdateClocks();
    Render();
    Band(true);
    RefreshSafeArea();
}

void Island::UpdateBars() {
    // The playing bars.
    bool bars = IsWindowVisible(surface.Handle()) && media.active && media.playing && style::Animations() &&
                ((content.kind == Kind::Compact && (content.source == Source::Media || std::find(neighbours.begin(), neighbours.end(), Source::Media) != neighbours.end())) ||
                 (content.kind == Kind::Card && content.source == Source::Media));
    // The squircle pill has no bars; only its card's waves move.
    if (squircled) bars = bars && content.kind == Kind::Card;
    if (IsWindowVisible(surface.Handle()) && content.kind == Kind::Card && style::Animations()) {
        const auto* currentItem = Activity(content.source);
        if (currentItem && live_view::LoadingBar(*currentItem)) bars = true;
    }
    if (bars) frame_timer::Start(surface.Handle(), kBars);
    else frame_timer::Stop(surface.Handle(), kBars);
}

void Island::UpdateClocks() {
    if (!IsWindowVisible(surface.Handle()) || (outputOrigin && outputOrigin->Active())) {
        for (UINT_PTR timer : {kBars, kScroll}) frame_timer::Stop(surface.Handle(), timer);
        KillTimer(surface.Handle(), kClock);
        clockDue = 0;
        return;
    }
    UpdateBars();
    // The running times.
    UINT clock = 0;
    const activity::Item* item = Activity(content.source);
    if (item && item->kind != activity::Kind::External && item->running && (content.kind == Kind::Compact || content.kind == Kind::Card))
        clock = content.kind == Kind::Card && content.source == Source::Stopwatch ? 100 : activity::NextLook(item, 1);
    else if (content.kind == Kind::Card && content.source == Source::Media && media.playing)
        clock = 500;
    if (squircled && content.kind == Kind::Card) {
        for (size_t i = 1; i < std::min(deckSources.size(), size_t(3)); ++i) {
            const auto* header = Activity(deckSources[i]);
            if (header && header->kind != activity::Kind::External && header->running) {
                const UINT next = activity::NextLook(header, 1);
                clock = clock ? std::min(clock, next) : next;
            }
        }
    }
    // The pill's day shows the timers and what plays: once a second while it is open.
    if (content.kind == Kind::Dashboard) clock = 1000;
    if (!clock) {
        KillTimer(surface.Handle(), kClock);
        clockDue = 0;
        return;
    }
    // A look already set for earlier stands: the list may be older than this moment, and a look is never put off.
    const ULONGLONG due = GetTickCount64() + clock;
    if (clockDue && clockDue <= due) return;
    clockDue = due;
    SetTimer(surface.Handle(), kClock, clock, nullptr);
}

void Island::MeasureIslandContent(const size_t& previousHeaders) {
    const auto wanted = TargetShape(content);
    if (wanted.bottom != to.bottom || wanted.right != to.right) {
        fromHeaders = previousHeaders;
        before = content;
        from = current;
        to = wanted;
        spring.Reset(0);
        spring.Target(1);
        if (style::Animations()) FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
        else current = to;
    }
}

void Island::Rearrange() {
    if (outputOrigin && outputOrigin->Active()) return;
    const size_t previousHeaders = DeckHeaders();
    ReadDeck(content.source);
    if (content.kind == Kind::Card) {
        if (!Present(content.source)) {
            SetExpanded(false);
            return;
        }
    }
    auto list = Sources();
    std::vector<Source> beside(list.size() > 1 ? list.begin() + 1 : list.end(), list.end());
    if (beside.size() > 2) beside.resize(2);
    if (beside != neighbours) {
        neighbourAge = beside.size() > neighbours.size() ? 0 : 10;
        neighbours = beside;
    }
    if (squircled && content.kind == Kind::Card) {
        MeasureIslandContent(previousHeaders);
    }
    // Only a resting island changes shape; a moment of volume or charge keeps its place.
    if (content.kind == Kind::Idle || content.kind == Kind::Compact) {
        Present(Resting(), 0);
        surface.SetInputArea(Covered(Union(current, to)));
        if (neighbourAge == 0 && style::Animations()) FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
        Render();
    } else {
        Render();
    }
    UpdateClocks();
}

bool Island::RefreshIslandSurface() {
    KillTimer(surface.Handle(), kExpiry);
    if (content.kind == Kind::Notice) {
        // The pointer on the card keeps it.
        POINT at;
        RECT window;
        GetCursorPos(&at);
        GetWindowRect(surface.Handle(), &window);
        float scale = surface.Scale();
        if (Inside(to, (at.x - window.left) / scale, (at.y - window.top) / scale)) {
            SetTimer(surface.Handle(), kExpiry, 2000, nullptr);
            return true;
        }
    }
    if (content.kind == Kind::Volume || content.kind == Kind::Charge || content.kind == Kind::Notice) {
        Present(Resting(), 0);
        Rearrange();
    }
    return false;
}

bool Island::UpdateContentKind(WPARAM& wParam) {
    if (wParam == kClock) clockDue = 0;
    if (wParam == kClock && (!fixedProbe || probeActivities)) {
        activities = activity::List();
        if ((content.kind == Kind::Compact || content.kind == Kind::Card) && !Present(content.source)) {
            Rearrange();
            return true;
        }
    }
    if (wParam == kClock) UpdateClocks();
    // Nothing to draw while a fullscreen window has the island hidden.
    if (IsWindowVisible(surface.Handle()) && !FrameClock::Instance().Running(this)) Render();
    return true;
}

void Island::ApplyIslandSetting(LPARAM& lParam) {
    auto* setting = reinterpret_cast<POWERBROADCAST_SETTING*>(lParam);
    if (setting && setting->PowerSetting == GUID_ACDC_POWER_SOURCE && setting->DataLength >= sizeof(DWORD)) {
        bool ac = *reinterpret_cast<DWORD*>(setting->Data) == 0;
        // The first notice only reports the current source; a change to AC after it is a plug-in.
        if (powerSeen && ac && !onAc) ShowCharge(BatteryPercent());
        powerSeen = true;
        onAc = ac;
    }
}

bool Island::UpdatePendingMedia() {
    MSG pending;
    while (PeekMessageW(&pending, surface.Handle(), MediaSession::kMediaMessage, MediaSession::kMediaMessage, PM_REMOVE)) {}
    media = session->Read();
    Log("media", std::string(media.active ? "active " : "none ") + Narrow(media.appId) + (media.playing ? " playing \"" : " \"") +
                     Narrow(media.title) + "\"" + (media.cover ? " cover" : ""));
    Rearrange();
    return true;
}

bool Island::UpdateWindowPosition(LPARAM& lParam) {
    auto* position = reinterpret_cast<WINDOWPOS*>(lParam);
    if (position && Expanded() && IsWindowVisible(Handle()) && !(position->flags & SWP_HIDEWINDOW)) {
        position->hwndInsertAfter = HWND_TOPMOST;
        position->flags &= ~SWP_NOZORDER;
        position->flags |= SWP_NOACTIVATE;
    }
    return false;
}

bool Island::ReleaseHeldSource() {
    const auto source = heldSource;
    CancelHold();
    longPressed = true;
    OpenSource(source);
    return true;
}

bool Island::HandleAudioEvent(UINT& message, LRESULT& result) {
    if (fixedProbe && (message == AudioWatcher::kVolumeMessage || message == AudioWatcher::kDeviceMessage ||
        message == MediaSession::kMediaMessage || (message == activity::kChangedMessage && !probeActivities) || message == WM_POWERBROADCAST)) {
        result = message == WM_POWERBROADCAST ? TRUE : 0;
        return true;
    }
    return false;
}

std::optional<bool> Island::HandleIslandWindow(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case kOrderMessage:
        orderPosted = false;
        KeepAbove();
        return true;
    case WM_SHOWWINDOW:
        if (!wParam) {
            CancelHold();
            for (UINT_PTR timer : {kBars, kScroll}) frame_timer::Stop(surface.Handle(), timer);
            KillTimer(surface.Handle(), kClock);
            clockDue = 0;
            headlinePlayer.Stop(surface.Handle());
            FrameClock::Instance().Stop(this);
            compactMask.Reset();
            compactDevice.Reset();
        }
        WatchOrder(wParam && Expanded());
        WatchOutside(wParam && Expanded());
        if (wParam) {
            UpdateClocks();
            QueueOrder(true);
        }
        return false;
    case WM_WINDOWPOSCHANGING: {
        return UpdateWindowPosition(lParam);
    }
    case AudioWatcher::kVolumeMessage:
        ShowVolume(int(wParam), lParam != 0);
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        ReadDeck(content.source);
        if (IsWindowVisible(Handle())) Render();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> Island::HandleIslandUpdate(UINT& message, WPARAM& wParam, LPARAM& lParam, LRESULT& result) {
    switch (message) {
    case MediaSession::kMediaMessage: {
        return UpdatePendingMedia();
    }
    case activity::kChangedMessage:
        activities = activity::List();
        Rearrange();
        return true;
    case WM_POWERBROADCAST:
        if (wParam == PBT_POWERSETTINGCHANGE) {
            ApplyIslandSetting(lParam);
        }
        result = TRUE;
        return true;
    case WM_TIMER:
        if (wParam == headlinePlayer.Timer()) {
            if (headlinePlayer.Tick(surface.Handle(), squircled && content.kind == Kind::Card && content.source == Source::Media, media)) Render();
            return true;
        }
        if (wParam == kHold && holdArmed) {
            return ReleaseHeldSource();
        }
        if (wParam == kBars || wParam == kClock || wParam == kScroll) {
            // Nobody sees it move while every display is off.
            if (wParam != kClock && !otb_display_on()) return true;
            return UpdateContentKind(wParam);
        }
        if (wParam == kExpiry) {
            if (RefreshIslandSurface()) return true;
        }
        return true;
    case kCollapseMessage:
        if (content.kind == Kind::Dashboard) ShowDashboard(false);
        else SetExpanded(false);
        return true;
    }
    return std::nullopt;
}

bool Island::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (PillHover(message, w, l)) return true;
    if (GestureMessage(message, w, l)) return true;
    if (HandleAudioEvent(message, result)) return true;
    if (auto handled = HandleIslandWindow(message, w, l)) return *handled;
    if (auto handled = HandleIslandUpdate(message, w, l, result)) return *handled;
    switch (message) {
    case kBandMessage:
        if (w == ABN_POSCHANGED) Band(true);
        RefreshSafeArea();
        return true;
    case kSafeAreaMessage:
        safeQueued = false;
        RefreshSafeArea();
        return true;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        PlaceHost();
        Render();
        RefreshSafeArea();
        return false;
    case WM_CLOSE:
        PostQuitMessage(0);
        return true;
    default:
        return false;
    }
}

void Island::ProbeMedia(const MediaSession::State& sample, bool fixed) {
    fixedProbe = fixed && GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0);
    media = sample;
    media.version = coverVersion + 1;
    if (fixedProbe) {
        activities.clear();
        preferred = Source::Media;
        KillTimer(surface.Handle(), kExpiry);
        Present(Resting(), 0);
    }
    Rearrange();
}

void Island::ShowVolume(int volume, bool muted) {
    if (content.kind == Kind::Card || content.kind == Kind::Dashboard) return;  // the open card is not interrupted
    Present(Content{Kind::Volume, std::clamp(volume, 0, 100), muted}, 1600);
}

bool Island::ShowBrightness(int percent) {
    if (content.kind == Kind::Card || content.kind == Kind::Dashboard || !IsWindowVisible(surface.Handle())) return false;
    Content next{Kind::Volume, std::clamp(percent, 0, 100)};
    next.light = true;
    Present(next, 1600);
    return true;
}

void Island::ShowCharge(int percent) {
    if (content.kind == Kind::Card || content.kind == Kind::Dashboard) return;
    Present(Content{Kind::Charge, percent, false}, 3000);
}

void Island::SetExpanded(bool expanded) {
    CancelHold();
    if (expanded == (content.kind == Kind::Card)) return;
    if (expanded) {
        auto list = Sources();
        if (list.empty()) return;
        Present(Content{Kind::Card, 0, false, list.front()}, 0);
        // A press anywhere outside the card closes it; the hook lives only while the card is open.
        WatchOutside(IsWindowVisible(Handle()));
    } else {
        WatchOutside(false);
        Present(Resting(), 0);
        Rearrange();
    }
}

void Island::WatchOutside(bool watch) {
    if (!watch) {
        if (outside) {
            UnhookWindowsHookEx(outside);
        }
        outside = nullptr;
        if (hooked == this) {
            hooked = nullptr;
        }
    } else if (!outside) {
        hooked = this;
        outside = SetWindowsHookExW(WH_MOUSE_LL, &Island::OutsideHook, GetModuleHandleW(nullptr), 0);
    }
}

LRESULT CALLBACK Island::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && !(hooked->outputOrigin && hooked->outputOrigin->Active()) && !hooked->fixedProbe &&
        (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hooked->surface.Handle(), &window);
        float scale = hooked->surface.Scale();
        float x = (data->pt.x - window.left) / scale, y = (data->pt.y - window.top) / scale;
        if (!Inside(hooked->to, x, y)) PostMessageW(hooked->surface.Handle(), kCollapseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

bool Island::ShowNotice(const NotificationFeed::Item& item, std::function<void(const NotificationFeed::Item&)> open) {
    if (content.kind == Kind::Card || content.kind == Kind::Dashboard || !IsWindowVisible(surface.Handle())) return false;
    notice = item;
    openNotice = std::move(open);
    bool shown = content.kind == Kind::Notice;
    Present(Content{Kind::Notice, 0, false}, 7000);
    if (shown) Render();
    return true;
}

bool Island::SkipsTrack() const {
    std::wstring app = media.appId;
    for (auto& c : app) c = wchar_t(std::towlower(c));
    for (const wchar_t* video : {L"chrome", L"msedge", L"browser", L"firefox", L"whale", L"brave", L"opera", L"netflix", L"youtube"})
        if (app.find(video) != std::wstring::npos) return false;
    return true;
}

void Island::CancelHold() {
    KillTimer(surface.Handle(), kHold);
    holdArmed = false;
    if (GetCapture() == surface.Handle()) ReleaseCapture();
}

bool Island::PressIslandItem(float& x, float& y) {
    if (content.kind == Kind::Notice) {
        // The chevron at the top right folds it; anywhere else opens the sender.
        bool fold = x >= to.right - 40 && y < to.top + 28;
        auto open = openNotice;
        NotificationFeed::Item item = notice;
        KillTimer(surface.Handle(), kExpiry);
        Present(Resting(), 0);
        Rearrange();
        if (!fold && open) open(item);
        return true;
    }
    if (content.kind == Kind::Compact) {
        D2D1_RECT_F sliver;
        for (int side : {-1, 1})
            if (squircled && Sliver(side, sliver) && x >= sliver.left - 2 && x < sliver.right + 2) {
                Step_(side);
                return true;
            }
        for (size_t i = 0; !squircled && i < neighbours.size(); ++i)
            if (Inside(Satellite(to, i, 1), x, y)) {
                preferred = neighbours[i];
                Rearrange();
                return true;
            }
        if (Inside(to, x, y)) {
            // A sign-in code is copied, the stash opens: no card for those.
            if (const auto* item = Activity(content.source); item && activity::DirectPress(item->kind)) {
                const auto copy = *item;
                if (!fixedProbe) activity::OpenItem(copy);
                if (copy.kind == activity::Kind::InternetHelper) activity::DismissItem(copy);
                return true;
            }
            SetExpanded(true);
        }
        return true;
    }
    return false;
}

bool Island::ControlIslandMedia(float& x, int& id, D2D1_RECT_F& rect) {
    if (id == kCover && content.source == Source::Media && MediaCard::CanOpen(media)) {
        const auto appId = media.appId;
        SetExpanded(false);
        if (probeOpenMedia) {
            probeOpenMedia(appId);
        } else {
            MediaCard::OpenApp(appId);
        }
        return true;
    }
    bool activityCard = content.source != Source::Media;
    if (!activityCard && session) {
        if (id == kPlay) session->PlayPause();
        else if (id == kShuffle) session->Shuffle();
        else if (id == kRepeat) session->Repeat();
        else if (id == kOutput) {
            if (openOutput) openOutput(OutputOrigin());
            else {
                SetExpanded(false);
                if (openSound) openSound();
            }
        } else if (id == kBack || id == kForward) {
            double step = id == kBack ? -10 : 10;
            // The squircle card has previous and next keys, as the phone's.
            if (!squircled && !SkipsTrack() && media.canSeek && media.duration > 0)
                session->Seek(std::clamp((media.Current() + step) / media.duration, 0.0, 1.0));
            else if (id == kBack) session->Previous();
            else session->Next();
        } else if (id == kSeek && media.canSeek && rect.right > rect.left) {
            session->Seek(std::clamp(double((x - rect.left) / (rect.right - rect.left)), 0.0, 1.0));
        } else if (id == kHead || !id) {
            SetExpanded(false);
        }
        return true;
    }
    return false;
}

void Island::PressIslandActivity(int& id) {
    if (id == kClockToggle || id == kClockReset || id == kClockLap) {
        if (const auto* item = Activity(content.source)) {
            const auto action = id == kClockToggle ? activity::Control::Toggle : id == kClockReset ? activity::Control::Reset : activity::Control::Lap;
            if (probeClock) probeClock(*item, action);
            else activity::ControlItem(*item, action);
        }
        return;
    }
    if (id == kOpen) {
        OpenSource(content.source);
    } else if (id == kClose) {
        if (const auto* item = Activity(content.source)) activity::DismissItem(*item);
    }
    else if (id == kStop) {
        SetExpanded(false);
        activity::StopRecording();
    } else {
        SetExpanded(false);
    }
}

void Island::InvokeLiveAction(int& id) {
    if (const auto* source = Activity(content.source)) {
        const auto item = *source;
        const auto action = live_view::Action(id - kLiveAction);
        if (action == live_view::Action::Open || action == live_view::Action::Close || action == live_view::Action::Leave) SetExpanded(false);
        live_view::Invoke(item, action);
        Render();
    }
    return;
}

void Island::Press(float x, float y) {
    if (fixedProbe && !probeOpenMedia && !openOutput)
        return;  // a synthetic flight target must never control the owner's real player
    if (PressIslandItem(x, y)) return;
    if (pilled && content.kind == Kind::Idle) {
        if (Inside(to, x, y)) ShowDashboard(true);
        return;
    }
    if (content.kind == Kind::Dashboard) {
        PressDashboard(x, y);
        return;
    }
    if (content.kind != Kind::Card) return;
    int id = 0;
    D2D1_RECT_F rect{};
    Source picked;
    for (auto it = spots.rbegin(); it != spots.rend() && !id; ++it)
        if (Inside(it->rect, x, y)) {
            id = it->id;
            rect = it->rect;
            picked = it->source;
        }
    if (id == kSourcePick) {
        SelectSource(picked, true);
        return;
    }
    if (id == kSourceList) {
        SourceList();
        return;
    }
    if (fixedProbe && id != kCover && !(id == kOpen && probeOpenMedia) && !(id == kOutput && openOutput) &&
        !(probeClock && (id == kClockToggle || id == kClockReset || id == kClockLap))) {
        return;
    }
    if (id >= kLiveAction) {
        return InvokeLiveAction(id);
    }
    if (ControlIslandMedia(x, id, rect)) return;
    return PressIslandActivity(id);
}

void Island::AnimateIslandSpring(auto& next, bool& same) {
    if (!same) {
        // The words leave at once; the shape moves from wherever it is now.
        contentAge = 0;
        from = current;
        to = TargetShape(next);
        spring.omega = squircled ? 22 : 34;
        spring.damping = squircled ? .82 : .86;
        spring.Reset(0);
        spring.Target(1);
        surface.SetInputArea(Covered(Union(from, to)));
        UpdateClocks();
        if (!style::Animations()) {
            spring.Reset(1);
            current = to;
            contentAge = neighbourAge = 10;
            surface.SetInputArea(Covered(to));
            Render();
            return;
        }
        FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    } else if (next.kind == Kind::Volume && style::Animations()) {
        // The fill runs to the new level.
        FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
    } else {
        levelShown = float(next.muted ? 0 : std::max(0, next.value));
        Render();
    }
}

void Island::Present(const Content& next, UINT holdMilliseconds) {
    bool same = next.kind == content.kind && next.source == content.source;
    if (!same) {
        before = content;
        swapDirection = 0;
        for (Marquee* marquee : {&pillTitle, &lineTitle, &cardTitle, &cardArtist}) marquee->Rest();
        // Charging fills from empty; a level that comes up shows where it already is.
        levelShown = next.kind == Kind::Charge ? 0.f : float(next.muted ? 0 : next.value);
        if (squircled && before.kind == Kind::Compact && next.kind == Kind::Compact) {
            const auto order = Ordered();
            const auto old = std::find(order.begin(), order.end(), before.source), fresh = std::find(order.begin(), order.end(), next.source);
            if (old != order.end() && fresh != order.end()) swapDirection = fresh > old ? 1 : -1;
        }
    }
    fromHeaders = DeckHeaders();
    content = next;
    if (next.kind == Kind::Card) ReadDeck(next.source);
    WatchOrder(Expanded() && IsWindowVisible(Handle()));
    if (Expanded()) {
        KeepAbove();
    }
    if (holdMilliseconds) SetTimer(surface.Handle(), kExpiry, holdMilliseconds, nullptr);
    return AnimateIslandSpring(next, same);
}

bool Island::Step(double seconds) {
    seconds *= style::Pace();
    spring.Step(seconds);
    contentAge += seconds;
    neighbourAge += seconds;
    current = Mix(from, to, float(spring.Value()));
    bool level = content.kind == Kind::Volume || content.kind == Kind::Charge;
    float aim = !level || content.muted ? 0.f : float(std::max(0, content.value));
    // The charge rises more slowly than a held key moves.
    if (level) levelShown += (aim - levelShown) * float(1 - std::exp(-seconds * (content.kind == Kind::Charge ? 4.5 : 20)));
    if (std::abs(aim - levelShown) < .25f) levelShown = aim;
    LARGE_INTEGER a, b, frequency;
    QueryPerformanceCounter(&a);
    Render();
    QueryPerformanceCounter(&b);
    QueryPerformanceFrequency(&frequency);
    renderMs += double(b.QuadPart - a.QuadPart) * 1000 / double(frequency.QuadPart);
    ++renderCount;
    // The charging light runs for as long as the pill shows it.
    bool settled = spring.AtRest() && contentAge > (squircled ? .5 : .42) && neighbourAge > .42 && (!level || levelShown == aim) &&
                   !(content.kind == Kind::Charge && contentAge < 3.0);
    if (settled) {
        current = to;
        Render();
        surface.SetInputArea(Covered(to));
        Log("island", "motion frames=" + std::to_string(renderCount) + " avg render ms=" + std::to_string(renderMs / renderCount));
        renderMs = 0;
        renderCount = 0;
    }
    return !settled;
}

ID2D1Bitmap* Island::Cover(ID2D1DeviceContext* context) {
    if (coverVersion != media.version) {
        coverVersion = media.version;
        cover.Reset();
        if (media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, cover.Put());
    }
    return cover.Get();
}

void Island::Scroll(ID2D1DeviceContext* context, Marquee& marquee, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& box,
                    D2D1_COLOR_F color, bool centred) {
    marquee.Draw(context, text, size, weight, box, color, centred);
    scrolls = scrolls || marquee.Moving();
}

void Island::Enlarge(size_t first, D2D1_POINT_2F from, float scale) {
    for (size_t i = first; i < spots.size(); ++i) {
        D2D1_RECT_F& r = spots[i].rect;
        r = D2D1::RectF(from.x + (r.left - from.x) * scale, from.y + (r.top - from.y) * scale, from.x + (r.right - from.x) * scale,
                        from.y + (r.bottom - from.y) * scale);
    }
}

void Island::DrawIslandContent(float& radius, ID2D1DeviceContext*& context) {
    Com<ID2D1RoundedRectangleGeometry> edge;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(current, radius, radius), edge.Put());
    SoftEdge(context, edge.Get(), surface.Scale());
    if (content.kind == Kind::Idle) return;
    // The content waits until the shape is most of the way there, then comes in out of a blur.
    float shown = Smooth((contentAge - .1) / .24);
    if (shown <= 0) return;
    Com<ID2D1RoundedRectangleGeometry> clip;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(current, radius, radius), clip.Put());
    // Laid out at the settled size, so the words do not slide about while the shape springs.
    D2D1_RECT_F box = to;
    Soft(context, (1 - shown) * 6, shown, clip.Get(), [&] {
        switch (content.kind) {
        case Kind::Compact:
            DrawCompact(context, box);
            break;
        case Kind::Volume:
        case Kind::Charge:
            DrawLevel(context, box);
            break;
        case Kind::Card:
            if (content.source == Source::Media) DrawMediaCard(context, box);
            else DrawActivityCard(context, box);
            break;
        case Kind::Notice:
            DrawNotice(context, box);
            break;
        default:
            break;
        }
    });
}

void Island::DrawIslandCircle() {
    if (squircled) {
        surface.Draw([&](ID2D1DeviceContext* context) { RenderSquircle(context); });
        return;
    }
    if (pilled) {
        surface.Draw([&](ID2D1DeviceContext* context) { RenderPill(context); });
        return;
    }
    float height = current.bottom - current.top;
    float round = content.kind == Kind::Card ? kCardRadius : content.kind == Kind::Notice ? 29.f : height / 2;
    float radius = std::min(round, height / 2);
    surface.Draw([&](ID2D1DeviceContext* context) {
        Com<ID2D1SolidColorBrush> black;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack), black.Put());
        if (!black) return;
        // The neighbours come out from behind the pill.
        if (content.kind == Kind::Compact) {
            float grown = Smooth(neighbourAge / .3);
            for (size_t i = 0; i < neighbours.size(); ++i) {
                D2D1_RECT_F circle = Satellite(current, i, grown);
                float half = (circle.right - circle.left) / 2;
                context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(circle.left + half, circle.top + half), half, half), black.Get());
                Com<ID2D1EllipseGeometry> ring;
                Graphics::Instance().D2DFactory()->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(circle.left + half, circle.top + half), half, half), ring.Put());
                SoftEdge(context, ring.Get(), surface.Scale());
                DrawSatellite(context, circle, neighbours[i], Smooth((neighbourAge - .12) / .22));
            }
        }
        context->FillRoundedRectangle(D2D1::RoundedRect(current, radius, radius), black.Get());
        return DrawIslandContent(radius, context);
    });
}

void Island::Render() {
    if (outputOrigin && outputOrigin->Active()) return;
    PlaceHost();
    surface.SetBackdropHidden(true);
    spots.clear();
    scrolls = false;
    // A title found running is drawn again with every frame until it has stopped.
    struct Pace {
        Island& island;
        ~Pace() {
            if (island.scrolls) frame_timer::Start(island.surface.Handle(), kScroll);
            else frame_timer::Stop(island.surface.Handle(), kScroll);
        }
    } pace{*this};
    headlinePlayer.Update(surface.Handle(), squircled && content.kind == Kind::Card && content.source == Source::Media, media);
    return DrawIslandCircle();
}

}  // namespace otb
