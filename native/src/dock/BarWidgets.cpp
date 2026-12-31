#include "dock/BarWidgets.h"
#include "gfx/Colours.h"
#include "dock/WidgetPlacement.h"
#include "dock/ReferenceLocalWidgets.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

#include "activity/OrielActivities.h"
#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "dock/CompanionCapture.h"
#include "dock/CompanionAppearance.h"
#include "shell/Pins.h"
#include "system/AiUsage.h"
#include "system/Cities.h"
#include "system/GoogleTasks.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "dock/Dock.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/MediaCard.h"
#include "ui/Readability.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr UINT_PTR kRead = 1, kOutside = 2, kInk = 3;
constexpr UINT kWeatherMessage = WM_APP + 41, kInkMessage = WM_APP + 42;
constexpr float kGap = 0, kCardWidth = 252, kCardHeight = 138, kCardRadius = 22;

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(colour::kWhite, alpha); }

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

ULONGLONG Ticks(const FILETIME& t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

std::vector<std::string> SplitKinds(const std::wstring& text,bool extended=false) {
    std::vector<std::string> out;
    std::string word;
    auto flush = [&] {
        if (!word.empty() && (word == "system" || word == "weather" || word == "battery" || word == "world" || word == "focus" || word == "media" || word == "storage" || word == "uptime" || word == "ai-usage" || word == "reminders" || (extended && reference_local::Handles(word))) &&
            std::find(out.begin(), out.end(), word) == out.end())
            out.push_back(word);
        word.clear();
    };
    for (wchar_t c : text) {
        if (c == L',' || c == L' ' || c == L';') flush();
        else if (c < 128) word += char(towlower(c));
    }
    flush();
    return out;
}

// The local name of a Windows zone id, as the dual clock widget names them.
std::wstring ZoneLabel(const std::wstring& id) {
    if (const auto* city = cities::Find(id)) return loc::T(city->compact);
    return id.size() > 10 ? id.substr(0, 10) : id;
}

// The time now in a Windows zone (looked up once; the registry walk takes some 35 ms).
bool TimeIn(const std::wstring& id, SYSTEMTIME& there, double& hours) {
    static DYNAMIC_TIME_ZONE_INFORMATION found{};
    static std::wstring last;
    if (last != id) {
        last.clear();
        DYNAMIC_TIME_ZONE_INFORMATION zone{};
        for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &zone) == ERROR_SUCCESS; ++i)
            if (id == zone.TimeZoneKeyName) {
                found = zone;
                last = id;
                break;
            }
        if (last.empty()) return false;
    }
    SYSTEMTIME utc, local;
    GetSystemTime(&utc);
    GetLocalTime(&local);
    TIME_ZONE_INFORMATION year{};
    DYNAMIC_TIME_ZONE_INFORMATION zone = found;
    if (!GetTimeZoneInformationForYear(utc.wYear, &zone, &year) || !SystemTimeToTzSpecificLocalTime(&year, &utc, &there)) return false;
    FILETIME a, b;
    SystemTimeToFileTime(&there, &a);
    SystemTimeToFileTime(&local, &b);
    hours = std::round((double(LONGLONG(Ticks(a) - Ticks(b)))) / 36000000000.0 * 10) / 10;
    return true;
}

std::wstring Clock(const SYSTEMTIME& t) {
    wchar_t text[16];
    swprintf(text, 16, L"%d:%02d", t.wHour, t.wMinute);
    return text;
}

// The focus countdown when one runs.
bool Focus(activity::Item& found) {
    return activity::oriel::CurrentCountdown(found);
}

std::wstring Minutes(double seconds) {
    int s = std::max(0, int(seconds + .5));
    wchar_t text[16];
    swprintf(text, 16, L"%d:%02d", s / 60, s % 60);
    return text;
}

// A sun, a cloud or rain for a weather code (WMO), drawn small.
void WeatherMark(ID2D1DeviceContext* context, int code, bool day, D2D1_POINT_2F c, float size) {
    Com<ID2D1SolidColorBrush> brush;
    const bool clear = code <= 1, rain = code >= 51;
    if (clear) {
        context->CreateSolidColorBrush(day ? Rgb(colour::kSun) : Rgb(colour::kMoon), brush.Put());
        if (!brush) return;
        context->FillEllipse(D2D1::Ellipse(c, size * .3f, size * .3f), brush.Get());
        if (day)
            for (int i = 0; i < 8; ++i) {
                float a = float(i * 3.14159265 / 4);
                context->DrawLine(D2D1::Point2F(c.x + std::cos(a) * size * .4f, c.y + std::sin(a) * size * .4f),
                                  D2D1::Point2F(c.x + std::cos(a) * size * .5f, c.y + std::sin(a) * size * .5f), brush.Get(), size * .07f);
            }
        return;
    }
    context->CreateSolidColorBrush(White(.92f), brush.Put());
    if (!brush) return;
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.x - size * .16f, c.y + size * .02f), size * .2f, size * .18f), brush.Get());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.x + size * .08f, c.y - size * .08f), size * .26f, size * .24f), brush.Get());
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - size * .36f, c.y, c.x + size * .36f, c.y + size * .2f), size * .1f, size * .1f), brush.Get());
    if (rain) {
        Com<ID2D1SolidColorBrush> drop;
        context->CreateSolidColorBrush(Rgb(colour::kRain), drop.Put());
        if (drop)
            for (int i = -1; i <= 1; ++i)
                context->DrawLine(D2D1::Point2F(c.x + i * size * .2f, c.y + size * .3f), D2D1::Point2F(c.x + i * size * .2f - size * .06f, c.y + size * .44f), drop.Get(),
                                  size * .07f);
    }
}

}  // namespace

BarWidgets::BarWidgets(bool topBar, std::function<bool(RECT& lane)> laneOf, Slot which)
    : top(topBar), slot(which), lane(std::move(laneOf)), strip(L"One TaskBar · 바 위젯", false, true), card(L"One TaskBar · 바 위젯 카드", false, true) {
    strip.SetDockGlass();
    strip.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    card.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return CardMessage(message, w, l, result); });
    Reload();
}

BarWidgets::~BarWidgets() {
    CancelDrag();
    if (peer) {
        peer->CancelDrag();
        peer->peer = nullptr;
        peer->peerFootprint = {};
        peer->ApplyStudioReflow();
    }
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&inkDark);
    if (strip.Handle()) {
        KillTimer(strip.Handle(), kRead);
        KillTimer(strip.Handle(), kOutside);
    }
}

void BarWidgets::Reload() {
    compactDarkInk.clear();
    CancelDrag();
    if (peer && !peer->pressedId.empty()) peer->CancelDrag();
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    const wchar_t* fallback = top ? L"system,weather,world" : L"system,weather,focus";
    pageOffset = overflow = 0;
    if (!top && !settings["ShowLowerBarWidgets"].Bool(true)) {
        // Leave BarWidgets (including order and individually hidden choices) untouched.
        kinds.clear();
        pills.clear();
        FrameClock::Instance().Stop(this);
        if (card.Visible()) card.Hide();
        mediaCoverBitmap.Reset();
        mediaCoverSource.Reset();
        mediaCoverContext = nullptr;
        opened = -1;
        folding = false;
        Hide();
        return;
    }
    if (Curated()) {
        // Fixed symmetric order: left wing (weather, world), right wing (system, ai-usage when AI apps are installed).
        kinds=slot==Slot::Right ? std::vector<std::string>{"system","ai-usage"} :
                                 std::vector<std::string>{"weather","world"};
    } else kinds=SplitKinds(settings[top ? "TopBarWidgets" : "BarWidgets"].String(fallback),Studio());
    zone = settings["BarWidgetZone"].String(L"UTC");
    zoneLabel = ZoneLabel(zone);
    // Weather is shown only when it is set up; AI usage is shown only when at least one of ChatGPT/Claude/Antigravity is installed.
    if (!Weather::Instance().Configured() && !probe) kinds.erase(std::remove(kinds.begin(), kinds.end(), "weather"), kinds.end());
    if (!probe && !ai_usage::HasAny()) kinds.erase(std::remove(kinds.begin(), kinds.end(), "ai-usage"), kinds.end());
    SYSTEM_POWER_STATUS power{};
    if (!probe && GetSystemPowerStatus(&power) && (power.BatteryFlag & 128))
        kinds.erase(std::remove(kinds.begin(), kinds.end(), "battery"), kinds.end());
    if(Studio()){
        if(std::find(kinds.begin(),kinds.end(),"weather")!=kinds.end())SnapshotForecast();
    } else if (slot == Slot::Right) kinds.clear();
    Fold();
    if(Studio() && !lastKernel)Read();
    Place();
}

std::wstring BarWidgets::WorldCapsule(const std::wstring& key) {
    SYSTEMTIME there{};double offset=0;
    return TimeIn(key,there,offset) ? ZoneLabel(key)+L" "+Clock(there) : L"";
}

D2D1_COLOR_F BarWidgets::Ink(float alpha) const {
    return dock_look::Ink(inkDark.value, alpha);
}

D2D1_COLOR_F BarWidgets::Ink(size_t index, float alpha) const {
    if (!Studio()) return Ink(alpha);
    bool dark = dock_look::DefaultDarkInk();
    if (index < pills.size() && dock_look::AdaptiveInkEnabled()) {
        const auto state = compactDarkInk.find(pills[index].kind);
        if (state != compactDarkInk.end()) dark = state->second;
    }
    return dock_look::Ink(dark ? 1.f : 0.f, alpha);
}

RECT BarWidgets::CompactInkArea(const Pill& pill) const {
    const float scale = strip.Scale();
    return {placed.left + LONG(std::lround(pill.left * scale)), placed.top,
            placed.left + LONG(std::lround((pill.left + pill.width) * scale)), placed.bottom};
}

void BarWidgets::Animate() {
    if (!FrameClock::Instance().Running(&inkDark)) FrameClock::Instance().Run(&inkDark, [this](double seconds) { return Glide(seconds); });
}

bool BarWidgets::Glide(double seconds) {
    if (!strip.Visible()) return false;
    inkDark.Step(seconds);
    arrive.Step(Studio() && style::Animations() ? companion_motion::UpperDelta(seconds) : seconds);
    bool moving = inkDark.Moving() || arrive.Moving();
    for (auto& tween : hover) {
        tween.Step(seconds);
        moving = moving || tween.Moving();
    }
    // Comes in from the bar: fades up and grows a little from its edge.
    const float v = std::clamp(arrive.value, 0.f, 1.f);
    strip.SetContentMotion(v, .92f + .08f * v, .5f, top ? 0.f : 1.f, 0);
    strip.SetPlateOpacity(v);
    strip.SetBackdropOpacity(v);
    Render();
    return moving;
}

void BarWidgets::SampleInk() {
    if (!dock_look::AdaptiveInkEnabled()) {
        KillTimer(strip.Handle(), kInk);
        return;
    }
    SYSTEM_POWER_STATUS power{};
    const bool batteryPower = GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
    SetTimer(strip.Handle(), kInk, batteryPower ? 2000 : 1000, nullptr);
    if (inkBusy || !strip.Visible() || probe) return;
    if (Studio()) {
        std::vector<CompactInkSample> samples;
        samples.reserve(pills.size());
        for (const auto& pill : pills) samples.push_back({pill.kind, CompactInkArea(pill), -1});
        if (samples.empty()) return;
        inkBusy = true;
        const HWND target = strip.Handle();
        dock_look::RunSample([target, samples = std::move(samples)]() mutable {
            for (auto& sample : samples) sample.value = dock_look::SampleLuminance(sample.area);
            auto* out = new std::vector<CompactInkSample>(std::move(samples));
            if (!PostMessageW(target, kInkMessage, 1, reinterpret_cast<LPARAM>(out)))
                delete out;
        });
        return;
    }
    RECT area = placed;
    inkBusy = true;
    HWND target = strip.Handle();
    dock_look::RunSample([area, target] {
        auto* value = new double(dock_look::SampleLuminance(area));
        if (!PostMessageW(target, kInkMessage, 0, reinterpret_cast<LPARAM>(value))) delete value;
    });
}

void BarWidgets::UseInk(double sampled) {
    inkBusy = false;
    if (sampled < 0) return;
    const bool dark = dock_look::SampleDarkInk(sampled, inkKnown, darkInk);
    const bool first = !inkKnown;
    inkKnown = true;
    if (dark == darkInk && !first) return;
    darkInk = dark;
    if (first) inkDark.value = darkInk ? 1.f : 0.f;
    inkDark.Start(darkInk ? 1.f : 0.f, .28, 1);
    Animate();
}

void BarWidgets::SetUpperFullscreenPresentation(float opacity, bool interactive, bool parked) {
    if (!top) return;
    if (upperInteractive && !interactive) {
        KillTimer(strip.Handle(), kHover);
        if (!pressedId.empty()) CancelDrag();
    }
    upperInteractive = interactive;
    strip.SetScenePresentation(opacity, interactive);
    card.SetScenePresentation(opacity, interactive);
    if (upperParked == parked) return;
    upperParked = parked;
    if (parked) {
        Hide();
        KillTimer(strip.Handle(), kRead);
    } else Place();
}

void BarWidgets::Hide() {
    if (!pressedId.empty()) CancelDrag();
    KillTimer(strip.Handle(), kInk);
    KillTimer(strip.Handle(), kHover);
    hovered=-1;
    Fold();
    if (studioCard && card.Visible()) {
        card.Hide();
        studioSpring.Rest(0);
        opened = -1;
        folding = false;
        FrameClock::Instance().Stop(this);
        ClearStudioFootprint();
    }
    if (strip.Visible()) {strip.Hide();lastIdle=lastKernel=lastUser=0;cpuHistory.clear();}
    // While hidden the timer only asks whether the bar is back (no readings); with nothing to show it stops.
    if (kinds.empty()) KillTimer(strip.Handle(), kRead);
    else SetTimer(strip.Handle(), kRead, 2000, nullptr);
}

void BarWidgets::ReadSystemPower() {
    const auto has = [&](const char* id) { return std::find(kinds.begin(),kinds.end(),id)!=kinds.end(); };
    const bool system = has("system");
    FILETIME idle, kernel, user;
    if (system && GetSystemTimes(&idle, &kernel, &user)) {
        bool validSample=false;
        ULONGLONG i = Ticks(idle), k = Ticks(kernel), u = Ticks(user);
        if (lastKernel) {
            ULONGLONG busy = (k - lastKernel) + (u - lastUser), quiet = i - lastIdle;
            if (busy > 0) {cpu = std::clamp(100.0 * double(busy - std::min(busy, quiet)) / double(busy), 0.0, 100.0);validSample=true;}
        }
        lastIdle = i;
        lastKernel = k;
        lastUser = u;
        if(validSample) cpuHistory.push_back(cpu);
        while (cpuHistory.size() > 40) cpuHistory.pop_front();
    }
    MEMORYSTATUSEX state{sizeof(state)};
    if (system && GlobalMemoryStatusEx(&state) && state.ullTotalPhys) {
        memory = state.dwMemoryLoad;
        memoryTotalGb = state.ullTotalPhys / 1073741824.0;
        memoryUsedGb = (state.ullTotalPhys - state.ullAvailPhys) / 1073741824.0;
    }
    SYSTEM_POWER_STATUS power{};
    if (has("battery") && GetSystemPowerStatus(&power) && power.BatteryLifePercent <= 100) {
        battery = power.BatteryLifePercent;
        charging = power.ACLineStatus == 1;
        batteryMinutes = power.BatteryLifeTime == DWORD(-1) ? -1 : int(power.BatteryLifeTime / 60);
    }else {battery=-1;batteryMinutes=-1;charging=false;}
    if (std::find(kinds.begin(), kinds.end(), "weather") != kinds.end()){
        auto& weather=Weather::Instance();
        if(Studio() && !studioHasForecast && weather.Current(studioForecast))SnapshotForecast();
        weather.Request(strip.Handle(), kWeatherMessage);
    }
}

void BarWidgets::Read() {
    if (kinds.empty() || (kinds.size() == 1 && kinds[0] == "world")) return;
    if (Studio()) reference_local::Refresh(kinds);
    const auto now = GetTickCount64();
    // System drive only. Never inspect directories or poll removable/network volumes.
    if (std::find(kinds.begin(), kinds.end(), "storage") != kinds.end() && (!diskChecked || now - diskChecked > 60000)) {
        diskChecked = now; WCHAR dir[MAX_PATH]{}; ULARGE_INTEGER available{},total{};
        if (GetSystemWindowsDirectoryW(dir,MAX_PATH) && dir[1] == L':') {
            dir[3]=0;
            if(GetDriveTypeW(dir)==DRIVE_FIXED && GetDiskFreeSpaceExW(dir,&available,&total,nullptr)){
                diskFree=available.QuadPart;diskTotal=total.QuadPart;
            }
        }
    }
    ReadSystemPower();
}

const MediaSession::State& BarWidgets::Media() const {
    static const MediaSession::State empty{};
    return readMedia ? readMedia() : empty;
}

void BarWidgets::MediaChanged() {
    if (!strip.Visible() || std::find(kinds.begin(), kinds.end(), "media") == kinds.end()) return;
    Place();
    if (opened >= 0 && opened < int(pills.size()) && pills[opened].kind == "media") RenderCard();
}

std::wstring BarWidgets::FormatStorageUsage(const std::string& kind) const {
    if (kind == "storage") return diskTotal ? std::to_wstring((diskTotal-diskFree)*100/diskTotal) + L"%" : L"—";
    if (kind == "media") {
        const auto& media = Media();
        return media.active && !media.title.empty() ? media.title : loc::T(L"미디어");
    }
    wchar_t text[64];
    if (kind == "system") {
        if (Studio()) {
            const auto reading = [](bool known, double load) {
                return known ? std::to_wstring(int(load + .5)) + L"%" : std::wstring(L"\u2014");
            };
            return L"CPU " + reading(!cpuHistory.empty(), cpu) + L"  \u00B7  RAM " + reading(memoryTotalGb > 0, memory);
        }
        swprintf(text, 64, L"%d%%  \u00B7  %d%%", int(cpu + .5), int(memory + .5));
        return text;
    }
    if (kind == "weather") {
        WeatherReport report;
        if (!ReadForecast(report)) return L"—";
        swprintf(text, 64, L"%d°", int(std::lround(report.temperature)));
        return text;
    }
    if (kind == "battery") {
        if (battery < 0) return L"—";
        swprintf(text, 64, L"%d%%", battery);
        return text;
    }
    if (kind == "world") {
        SYSTEMTIME there;
        double hours = 0;
        return zoneLabel + L" " + (TimeIn(zone, there, hours) ? Clock(there) : std::wstring(L"—"));
    }
    activity::Item item;
    return Focus(item) ? Minutes(item.seconds) : loc::T(L"집중");
}

std::wstring BarWidgets::PillText(const std::string& kind) const {
    if(Studio() && reference_local::Handles(kind))return reference_local::Compact(kind);
    if (kind == "more") return L"+" + std::to_wstring(overflow);
    if (kind == "ai-usage") {
        std::wstring text = ai_usage::CompactSummary();
        return text.empty() ? std::wstring(L"AI") : text;
    }
    if (kind == "reminders") {
        size_t n = google_tasks::List().size();
        return n ? loc::T(L"리마인더") + L" " + std::to_wstring(n) : loc::T(L"리마인더");
    }
    if (kind == "uptime") {
        const auto minutes=GetTickCount64()/60000;
        return std::to_wstring(minutes/60)+L":"+(minutes%60<10?L"0":L"")+std::to_wstring(minutes%60);
    }
    return FormatStorageUsage(kind);
}

const char* BarWidgets::PillGlyph(const std::string& kind) const {
    if(Studio() && reference_local::Handles(kind))return reference_local::Glyph(kind);
    if (kind == "more") return "chevron";
    if (kind == "ai-usage") return "sparkle";
    if (kind == "reminders") return "clipboard";
    if (kind == "storage") return "folder";
    if (kind == "uptime") return "timer";
    if (kind == "media") return Media().playing ? "pause" : "play";
    if (kind == "system") return "task-manager";
    if (kind == "battery") return charging ? "bolt" : "battery-plain";
    if (kind == "world") return "internet";
    if (kind == "focus") return "focus";
    return nullptr;  // weather draws its own mark
}

void BarWidgets::Measure() {
    pills.clear();
    total = 0;
    for (const auto& kind : kinds) {
        float width = draw::TextWidth(PillText(kind), Studio()?14.f:12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + height + (Studio()?13.f:10.f);
        if (kind == "media") width = std::min(width, height + 112.f);
        if (Studio() && kind == "system") {
            // Changing number of digits should not push neighbouring capsules.
            width = draw::TextWidth(L"CPU 100%  \u00B7  RAM 100%", 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + height + 13.f;
        }
        pills.push_back(Pill{kind, total, width});
        total += width + (Studio() ? 8.f : kGap);
    }
    if (!pills.empty()) total -= Studio() ? 8.f : kGap;
}

// The curated bank shows two, one or none of its extras depending on the room; a change of that needs a new layout.
bool BarWidgets::CuratedStageChanged(const RECT& old, const RECT& next) const {
    const auto stage=[&](const RECT& area) {
        const float room=(area.right-area.left)/strip.Scale();
        return room+.01f>=curatedFullWidth ? 2 : room+.01f>=curatedPriorityWidth ? 1 : 0;
    };
    return stage(old)!=stage(next) || (stage(next)==0 && old.right-old.left!=next.right-next.left);
}

void BarWidgets::FollowCompanionLane(const RECT& fixedControls, const RECT& fixedDetail) {
    if (!Studio() || !lane) return;
    RECT next{};
    if (!lane(next)) {
        if(!studioLaneUnavailable) {
            studioLaneUnavailable=true;
            if(strip.Visible())Hide();
        }
        return;
    }
    if(studioLaneUnavailable) {
        studioLaneUnavailable=false;
        Place();
        return;
    }
    const auto old=studioLane;
    const bool fixedChanged=!EqualRect(&fixedFootprint, &fixedControls) || !EqualRect(&fixedDetailFootprint,&fixedDetail);
    fixedFootprint=fixedControls;
    fixedDetailFootprint=fixedDetail;
    if (!strip.Visible() || IsRectEmpty(&old)) return;
    // Do not shift our own lane/anchors while our studio card is open and animating;
    // otherwise the right-side card pushing status/clipboard creates a layout feedback bounce.
    if (card.Visible() && !folding) return;
    if (std::abs(next.top-old.top)>1 || std::abs(next.bottom-old.bottom)>1) { Place(); return; }
    next.top=old.top;
    next.bottom=old.bottom;
    if (EqualRect(&old, &next) && !fixedChanged) return;
    if(Curated() && !card.Visible()){
        if (CuratedStageChanged(old, next)) {
            Place();
            return;
        }
    }
    const LONG delta=slot==Slot::Right ? next.left-old.left : next.right-old.right;
    OffsetRect(&compactPlaced, delta, 0);
    studioLane=next;
    ApplyStudioReflow();
}

void BarWidgets::LowerLaneChanged() {
    RECT available{};
    if (top || !lane || !lane(available)) {
        if (!top) Hide();
        return;
    }
    if (!strip.Visible() || !EqualRect(&available, &lastLowerLane)) Place();
}

void BarWidgets::HideInactiveStrip() {
    // One glass capsule like the dock's status capsule, the widgets side by side inside it.
    const D2D1_RECT_F shape = D2D1::RectF(0, 0, total, height);
    if (Studio()) DrawStudioPlate();
    else {
        clipLayout.clear();
        strip.SetGlassShape(shape, height / 2);
        strip.DrawPlate([&](ID2D1DeviceContext* context) { material::DockPlate(context, shape, height / 2); });
    }
    Tween off;
    off.from = off.to = off.value = 0;
    hover.resize(pills.size(), off);
    if (!strip.Visible()) {
        // the pale or dark glass's own ink until the backdrop is read.
        if (!inkKnown) inkDark.value = dock_look::DefaultDarkInk() ? 1.f : 0.f;
        arrive.value = 0;
        arrive.Start(1, .34, .86);
        strip.SetContentMotion(0, .92f, .5f, top ? 0.f : 1.f, 0);
        strip.SetPlateOpacity(0);
        strip.SetBackdropOpacity(0);
        Render();
        strip.Show();
        Animate();
        SampleInk();
    } else {
        Render();
    }
    if (studioCard && card.Visible() && !studioKind.empty()) {
        const auto selected=std::find_if(pills.begin(),pills.end(),[&](const auto& pill){return pill.kind==studioKind;});
        if (selected!=pills.end()) {
            opened=int(selected-pills.begin());
            const RECT anchor=RestAnchor(*selected);
            if(!folding && (studioRestAnchor.top!=anchor.top || studioRestAnchor.bottom!=anchor.bottom || studioHeight!=StudioHeight(selected->kind))){
                const bool wasPreview=preview;Open(size_t(opened));preview=wasPreview;
            }
        } else Fold();
    }
}

void BarWidgets::FitVisiblePills(const float& room) {
    if(Curated() && !pills.empty()){
        // Never substitute +N for a utility. Adapt without exposing an editor
        // or touching the saved layout from an older build.
        curatedFullWidth=total;
        curatedPriorityWidth=pills.back().width;
        if(total>room+.01f && pills.size()>1)pills.erase(pills.begin(),std::prev(pills.end()));
        if(pills.size()==1){
            auto& kept=pills.front();
            kept.left=0;
            kept.width=std::min(kept.width,room);
            total=kept.width;
        }
    }else if((!top || style::companionBar) && total>room && room>=48 && !pills.empty()){
        if(pageOffset>=pills.size())pageOffset=0;
        const auto all=pills; const float moreW=std::min(52.f,std::max(33.f,room*.24f));
        pills.clear();total=0;
        for(size_t k=0;k<all.size();++k){
            auto p=all[(pageOffset+k)%all.size()];
            float remaining=room-moreW-total;
            if(remaining<18 || (k && p.width>remaining))break;
            p.width=std::min(p.width,remaining);p.left=total;pills.push_back(p);total+=p.width;
        }
        if(!pills.empty()){
            shownOnPage=pills.size();overflow=all.size()-shownOnPage;
            pills.push_back({"more",total,moreW});total+=moreW;
        }else{pills=all;total=0;for(auto& p:pills)total+=p.width;}
    } else pageOffset=0;
}

void BarWidgets::FindFreeLane(RECT& free, const float& scale) {
    if (!Studio() && opened >= int(pills.size())) Fold();
    const int w = std::min(int(free.right-free.left), int(std::ceil(total * scale))), h = int(std::ceil(height * scale));
    const int x = !top && style::companionBar ? free.left+(free.right-free.left-w)/2 :
        top && (!Studio() || slot == Slot::Right) ? free.left : free.right - w;
    const int y = (free.top + free.bottom - h) / 2;
    strip.SetSmoothViewport(Studio());
    if (Studio()) {
        compactPlaced = {x, y, x+w, y+h};
        studioLane = {free.left, y, free.right, y+h};
        for (auto& p : pills) p.restLeft = p.left;
        LayoutStudioStrip();
    } else {
        if (studioRegion) {
            SetWindowRgn(strip.Handle(), nullptr, FALSE);
            studioRegion = false;
        }
        if (!strip.Visible() || x != placed.left || y != placed.top || w != placed.right - placed.left || h != placed.bottom - placed.top) {
            strip.Place(x, y, w, h);
            placed = {x, y, x+w, y+h};
        }
    }
    if (!top && opened >= 0 && opened < int(pills.size()) && !folding && card.Visible()) PlaceCard(size_t(opened));
    if (Studio()) dock_look::ConfigureBackdrop(strip);
    else {
        strip.SetBackdropBlur(-1);
        strip.SetBackdropHidden(false);
    }
}

void BarWidgets::Place() {
    if (upperParked) return;
    RECT free{};
    if (kinds.empty() || !lane || !lane(free)) {
        Hide();
        return;
    }
    if (!top) lastLowerLane = free;
    const HMONITOR monitor = MonitorFromRect(&free, MONITOR_DEFAULTTONEAREST);
    strip.UseMonitorDpi(monitor);
    const float scale = strip.Scale();
    // As tall as the dock piece beside it (the status capsule), a little less in the thin top bar.
    height = std::clamp((free.bottom - free.top) / scale - (top && !Studio() ? 4.f : 0.f), 20.f, 48.f);
    Measure();
    // Drop pills from the far end until they fit the free part.
    const float room = (free.right - free.left) / scale;
    overflow=0;shownOnPage=0;
    FitVisiblePills(room);
    while (!pills.empty() && total > room+.01f) {
        total -= pills.back().width + (pills.size() > 1 ? (Studio() ? 8.f : kGap) : 0);
        pills.pop_back();
    }
    if (pills.empty()) {
        Hide();
        return;
    }
    FindFreeLane(free, scale);
    HideInactiveStrip();
    SetTimer(strip.Handle(), kRead, probe ? 60000 : 2000, nullptr);
}

void BarWidgets::Render() {
    strip.Draw([&](ID2D1DeviceContext* context) {
        for (size_t i=0;i<pills.size();++i)
            if (StripPaints(pills[i])) DrawCompactFace(context,i,pills[i]);
    });
}

void BarWidgets::DrawSystemPill(ID2D1DeviceContext*& context, auto& pill, auto& tone) {
    const D2D1_POINT_2F mark = D2D1::Point2F(pill.left + height / 2 + 1, height / 2);
    if (const char* glyph = PillGlyph(pill.kind)){
        const auto color = tone(.92f);
        glyphs::Draw(context,glyph,color,mark,std::min(height*.48f,18.f));
    }
    else {
        WeatherReport report;
        bool known = ReadForecast(report);
        if(known) WeatherMark(context,report.code,report.day,mark,std::min(height*.58f,22.f));
        else draw::Label(context,L"·",12,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Center,D2D1::RectF(mark.x-6,0,mark.x+6,height),tone(.65f),false);
    }
    const float end=pill.left+pill.width-6, start=pill.left+height+1;
    if(Curated() && end-start<22)return; // the narrow priority capsule is a single glyph
    const auto text = PillText(pill.kind);
    const bool system = Studio() && pill.kind == "system";
    const size_t sep = system ? text.find(L"  \u00B7  ") : std::wstring::npos;
    if (sep != std::wstring::npos &&
        draw::TextWidth(text, 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD) > end - start) {
        // The overflow page can trim the first pill. Keep both counters present.
        const float mid = height * .5f;
        const float font = std::clamp((end-start) * .18f, 8.f, 10.5f);
        draw::Label(context, text.substr(0, sep), font, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    Align::Leading, D2D1::RectF(start,2,end,mid+1), tone(.95f), false);
        draw::Label(context, text.substr(sep+5), font, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    Align::Leading, D2D1::RectF(start,mid-1,end,height-2), tone(.95f), false);
    } else {
        draw::Label(context, text, Studio()?14.f:12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    Align::Leading, D2D1::RectF(start,0,end,height), tone(.95f), false);
    }
}

void BarWidgets::DrawCompactFace(ID2D1DeviceContext* context,size_t i,const Pill& pill,bool highlight) {
    const auto tone = [&](float alpha) { return Ink(i, alpha); };
    const D2D1_RECT_F box = D2D1::RectF(pill.left + 3, 3, pill.left + pill.width - 3, height - 3);
    const float radius = (height - 6) / 2;
    const float lit = int(i) == opened ? 1.f : i < hover.size() ? std::clamp(hover[i].value, 0.f, 1.f) : 0.f;
    if (highlight && lit > .01f) Round(context, box, radius, tone((int(i) == opened ? .16f : .1f) * lit));
    if (i > 0 && !Studio()) Round(context, D2D1::RectF(pill.left - .5f, height * .3f, pill.left + .5f, height * .7f), 0, tone(.18f));
    activity::Item focus;
    if (!Studio() && pill.kind == "focus" && Focus(focus) && focus.total > 0) {
        // What has passed of the session, a thin line under the words.
        const float from = box.left + height * .5f, to = box.right - height * .3f;
        const double done = std::clamp(1 - focus.seconds / focus.total, 0.0, 1.0);
        Round(context, D2D1::RectF(from, height - 7.5f, to, height - 5.5f), 1, tone(.18f));
        Round(context, D2D1::RectF(from, height - 7.5f, from + float((to - from) * done), height - 5.5f), 1, tone(.85f));
    }
    return DrawSystemPill(context, pill, tone);
}

bool BarWidgets::UpdatePillAnimation(LPARAM& lParam) {
    const float x = GET_X_LPARAM(lParam) / strip.Scale();
    int now = -1;
    for (size_t i = 0; i < pills.size(); ++i)
        if (pills[i].visible && x >= pills[i].left && x < pills[i].left + pills[i].width) now = int(i);
    if (now != hovered) {
        if (hovered >= 0 && size_t(hovered) < hover.size()) hover[size_t(hovered)].Start(0, .2, 1);
        if (now >= 0 && size_t(now) < hover.size()) hover[size_t(now)].Start(1, .16, 1);
        Animate();
        hovered = now;
        if(Studio()){KillTimer(strip.Handle(),kHover);if(now>=0 && (now!=opened || (awayRetraction&&folding)))SetTimer(strip.Handle(),kHover,folding?1:250,nullptr);}
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, strip.Handle(), 0};
        TrackMouseEvent(&track);
        Render();
    }
    return true;
}

bool BarWidgets::CheckCardPointer() {
    if(probe)return true; // Owned fixtures never follow desktop buttons or Escape.
    // A press anywhere but on the strip or the card folds the card.
    const bool down = GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0;
    if(preview && studioCard){POINT p{};GetCursorPos(&p);TrackStudio(p,GetTickCount64());}
    if (GetAsyncKeyState(VK_ESCAPE) < 0) Fold();
    else if (down) {
        POINT at;
        GetCursorPos(&at);
        HWND under = WindowFromPoint(at);
        if (under != strip.Handle() && under != card.Handle() && GetAncestor(under,GA_ROOTOWNER)!=card.Handle()) Fold();
    }
    return true;
}

void BarWidgets::SelectWidgetSample(auto& samples) {
    bool changed = false;
    for (const auto& sample : *samples) {
        if (sample.value < 0) continue;
        const auto pill = std::find_if(pills.begin(), pills.end(), [&](const auto& item) { return item.kind == sample.kind; });
        if (pill == pills.end()) continue;
        const RECT area = CompactInkArea(*pill);
        if (!EqualRect(&sample.area, &area)) continue;
        const auto state = compactDarkInk.find(sample.kind);
        const bool known = state != compactDarkInk.end();
        const bool wasDark = known ? state->second : dock_look::DefaultDarkInk();
        const bool dark = dock_look::SampleDarkInk(sample.value, known, wasDark);
        compactDarkInk[sample.kind] = dark;
        changed |= dark != wasDark;
    }
    if (changed) {
        Render();
        if (studioCard && opened >= 0 && card.Visible()) RenderCard();
    }
}

bool BarWidgets::BeginWidgetPress() {
    if (!pressedId.empty() || (peer && !peer->pressedId.empty())) return true;
    if (!strip.Visible()) {
        Place();
        return true;
    }
    Read();
    // Recheck the actual lane too: taskbar/alignment changes can happen without a text-width change.
    Place();
    if (opened >= 0) RenderCard();
    return true;
}

bool BarWidgets::SetWidgetSamples(WPARAM& wParam, LPARAM& lParam) {
    if (wParam == 1) {
        std::unique_ptr<std::vector<CompactInkSample>> samples(reinterpret_cast<std::vector<CompactInkSample>*>(lParam));
        inkBusy = false;
        if (!Studio() || !strip.Visible() || !dock_look::AdaptiveInkEnabled() || !samples) return true;
        SelectWidgetSample(samples);
        return true;
    }
    auto* value = reinterpret_cast<double*>(lParam);
    UseInk(value ? *value : -1);
    delete value;
    return true;
}

bool BarWidgets::EndWidgetHover() {
    if (!upperInteractive) { KillTimer(strip.Handle(), kHover); return true; }
    if (!pressedId.empty() || (peer && !peer->pressedId.empty())) { KillTimer(strip.Handle(), kHover); return true; }
    KillTimer(strip.Handle(),kHover);
    if(Studio() && hovered>=0 && size_t(hovered)<pills.size() && pills[hovered].kind!="more" &&
            (opened<0 || preview || folding)){
        Open(size_t(hovered));preview=true;
    }
    return true;
}

bool BarWidgets::HitTestPills(LPARAM& lParam) {
    const float x = GET_X_LPARAM(lParam) / strip.Scale();
    for (size_t i = 0; i < pills.size(); ++i)
        if (pills[i].visible && x >= pills[i].left && x < pills[i].left + pills[i].width) {
            WidgetClick(i);
            return true;
        }
    return true;
}

std::optional<bool> BarWidgets::DispatchStripEvents(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case WM_TIMER:
        if(wParam==kHover){
            return EndWidgetHover();
        }
        if (wParam == kRead) {
            return BeginWidgetPress();
        }
        if (wParam == kInk) {
            SampleInk();
            return true;
        }
        if (wParam == kOutside) {
            return CheckCardPointer();
        }
        return false;
    case kInkMessage: {
        return SetWidgetSamples(wParam, lParam);
    }
    case kWeatherMessage:
        if(Studio())SnapshotForecast();
        Measure();
        Place();
        return true;
    case WM_MOUSEMOVE: {
        return UpdatePillAnimation(lParam);
    }
    }
    return std::nullopt;
}

bool BarWidgets::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (DragMessage(message, w, l)) { result = 0; return true; }
    if (auto handled = DispatchStripEvents(message, w, l)) return *handled;
    switch (message) {
    case WM_MOUSELEAVE:
        KillTimer(strip.Handle(),kHover);
        if (hovered >= 0 && size_t(hovered) < hover.size()) hover[size_t(hovered)].Start(0, .2, 1);
        Animate();
        hovered = -1;
        Render();
        return true;
    case WM_MOUSEWHEEL:
        if(overflow){ChangePage(GET_WHEEL_DELTA_WPARAM(w)<0?1:-1);return true;}return false;
    case WM_LBUTTONUP: {
        return HitTestPills(l);
    }
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        Place();
        return true;
    default:
        return false;
    }
}

void BarWidgets::WidgetClick(size_t i, const RECT* pressedSource) {
    if (i >= pills.size()) return;
    KillTimer(strip.Handle(), kHover);
    if (int(i) == opened && folding) Open(i);
    else if (int(i) == opened && preview) { preview = false; awaySince = 0; }
    else if (int(i) == opened) Fold();
    else Open(i,pressedSource);
}

void BarWidgets::ChangePage(int direction) {
    if(Curated() || (top && !style::companionBar) || !overflow || !shownOnPage || kinds.empty())return;
    const auto step=std::max<size_t>(1,shownOnPage);
    pageOffset=(pageOffset+(direction>0?step:kinds.size()-step))%kinds.size();
    if (opened >= 0) {
        card.Hide(); opened=-1; folding=false;
        FrameClock::Instance().Stop(this);
        KillTimer(strip.Handle(),kOutside);
        ClearStudioFootprint();
    }
    Place();
    if(style::Animations()){arrive.value=.67f;arrive.Start(1,.2,.86);Animate();}
}
RECT BarWidgets::RestAnchor(const Pill& pill) const {
    const float scale=strip.Scale();
    return {compactPlaced.left+LONG(std::lround(pill.restLeft*scale)),compactPlaced.top,
            compactPlaced.left+LONG(std::lround((pill.restLeft+pill.width)*scale)),compactPlaced.bottom};
}

void BarWidgets::PositionStudioCard(const std::string& kind, const bool& same, const bool& reverse) {
    const auto cardShape = D2D1::RectF(0,0,studioCard ? studioWidth : kCardWidth,studioCard ? studioHeight : kCardHeight);
    const float corner = studioCard ? 21.f : kCardRadius;
    if (studioCard) {
        // This is the source dock-material capsule at a larger size, not a panel-themed window.
        dock_look::ConfigureBackdrop(card);
    } else {
        card.SetBackdropBlur(-1);
        card.SetBackdropHidden(false);
    }
    card.SetGlassShape(cardShape, corner);
    const int level = studioCard ? 0 : readability::At(card.Handle(), card.Scale());
    card.DrawPlate([&](ID2D1DeviceContext* context) {
        if (studioCard) material::DockPlate(context, cardShape, corner);
        else material::GlassPlate(context, cardShape, corner, true, level);
    });
    unfold.value = same || !style::Animations()?1.f:0.f;
    unfold.Start(1, studioCard?.23:.32, studioCard?1:.82);
    if(studioCard){
        card.SetContentClip(nullptr);
        if(!same || reverse)studioSpring.Target(true,style::Animations(),!same);
        StudioMotion(float(studioSpring.value));
    }else card.SetContentClip(nullptr);
    RenderCard();
    card.Show();
    if (studioCard) {
        OwnStudioSource(kind);
        PublishStudioFootprint();
    }
    SetTimer(strip.Handle(), kOutside, 80, nullptr);
    Render();
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
}

void BarWidgets::MeasureStudioLane(size_t& index, const float& scale, const int& w, const int& pillCentre, const int& gap,
    int& shownWidth, int& x) {
    (void)pillCentre;
    // Keep the chosen widget on its original wing without covering the next
    // target. On the right wing, anchor cleanly from the pill's left/center inside
    // the right lane so the card never jumps away from its pill or clips the monitor edge.
    const int room=studioLane.right-studioLane.left;
    const int rim=int(std::ceil(9.f*scale));
    float leftNeed=0,rightNeed=0;
    for(size_t i=0;i<pills.size();++i){
        if(i==index)continue;
        const float used=pills[i].width*scale+float(gap);
        if(i<index)leftNeed+=used;else rightNeed+=used;
    }
    const int reserve=int(std::ceil(leftNeed))+int(std::ceil(rightNeed))+2*rim;
    const int available=room-reserve;
    const int preferredX = (slot == Slot::Right)
        ? (int(studioRestAnchor.left) + w <= int(studioLane.right) - rim
               ? int(studioRestAnchor.left)
               : int(studioRestAnchor.right) - w)
        : (int(studioRestAnchor.right) - w >= int(studioLane.left) + rim
               ? int(studioRestAnchor.right) - w
               : int(studioRestAnchor.left));
    if(available>=int(206.f*scale)){
        shownWidth=std::min(w,available);
        const int leftAnchor = int(studioRestAnchor.left) + shownWidth <= int(studioLane.right) - rim
            ? int(studioRestAnchor.left)
            : int(studioRestAnchor.right) - shownWidth;
        const int rightAnchor = int(studioRestAnchor.right) - shownWidth >= int(studioLane.left) + rim
            ? int(studioRestAnchor.right) - shownWidth
            : int(studioRestAnchor.left);
        const int lo=int(studioLane.left)+int(std::ceil(leftNeed))+rim;
        const int hi=int(studioLane.right)-int(std::ceil(rightNeed))-shownWidth-rim;
        if(lo<=hi)x=std::clamp(slot==Slot::Right ? leftAnchor : rightAnchor,lo,hi);
    }else if(room>=w){
        const int safeRim=std::min((room-w)/2,rim);
        x=std::clamp(preferredX,int(studioLane.left)+safeRim,int(studioLane.right)-w-safeRim);
    }
}

// The host window keeps to its monitor; a card that would leave it on the right moves in.
void BarWidgets::FitStudioHost(const RECT& screen, int w, int h, int y, int shownWidth, int padding, int& x, int& hostLeft, int& hostRight) {
    if (hostRight > int(screen.right)) {
        int shift = hostRight - int(screen.right);
        x = std::max(int(screen.left) + padding, x - shift);
        studioBox = {x, y, x + shownWidth, y + h};
        hostLeft = std::max(int(screen.left), std::min({x, int(studioAnchor.left), int(studioRestAnchor.left)}) - padding);
        hostRight = std::min(int(screen.right), std::max({x + shownWidth, x + w, int(studioAnchor.right), int(studioRestAnchor.right)}) + padding);
    }
    hostLeft = std::max(int(screen.left), hostLeft);
}

void BarWidgets::PlaceStudioBounds(size_t& index, const std::string& kind, const RECT& pressed) {
    opened = int(index);
    folding = false;
    const float scale = strip.Scale();
    studioHeight=StudioHeight(kind);
    const int w = int(std::ceil((studioCard?studioWidth:kCardWidth) * scale)), h = int(std::ceil((studioCard?studioHeight:kCardHeight) * scale));
    if (!studioCard) studioAnchor=studioRestAnchor=pressed;
    const int pillCentre = (studioRestAnchor.left + studioRestAnchor.right) / 2;
    HMONITOR monitor = MonitorFromRect(&placed, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    const RECT bounds = info.rcWork;
    const int gap = int(8 * scale);
    const int below = bounds.bottom - placed.bottom, above = placed.top - bounds.top;
    // A bottom-dock widget can also sit at the top. Pick the side that actually has room.
    cardBelow = below >= h + gap && (top || above < h + gap);
    if (below < h + gap && above < h + gap) cardBelow = below > above;
    int shownWidth=w;
    int x=std::clamp(pillCentre-shownWidth/2,int(bounds.left),std::max(int(bounds.left),int(bounds.right)-shownWidth));
    if (studioCard) {
        MeasureStudioLane(index, scale, w, pillCentre, gap, shownWidth, x);
    }
    // On an appbar monitor the work area excludes the actual bar; the expanded face must start AT its source.
    const int y = studioCard ? std::clamp(int(cardBelow ? placed.top : placed.bottom-h),int(info.rcMonitor.top),std::max(int(info.rcMonitor.top),int(info.rcMonitor.bottom)-h))
        : std::clamp(int(cardBelow ? placed.bottom+gap : placed.top-h-gap),int(bounds.top),std::max(int(bounds.top),int(bounds.bottom)-h));

    studioBox={x,y,x+shownWidth,y+h};
    card.UseMonitorDpi(monitor);
    const int padding=studioCard?int(std::ceil(8*scale)):0;
    int hostLeft=studioCard ? std::min({x,int(studioAnchor.left),int(studioRestAnchor.left)})-padding : x;
    int hostRight=studioCard ? std::max({x+shownWidth,x+w,int(studioAnchor.right),int(studioRestAnchor.right)})+padding : x+w;
    if (studioCard) {
        FitStudioHost(info.rcMonitor, w, h, y, shownWidth, padding, x, hostLeft, hostRight);
    }
    studioPad=(x-hostLeft)/scale;
    card.ResetElasticPose();
    card.Place(hostLeft,y,hostRight-hostLeft,h+(studioCard?int(std::ceil(studioHeight*.10f*scale)):0));
    if (!top) PlaceCard(index);
}

void BarWidgets::RetargetStudioPill(const std::string& kind) {
    studioRetargetFrom.clear();
    studioRetargetProgress=1;
    if (card.Visible() && style::Animations()) {
        for(const auto& pill:pills)
            if(StripPaints(pill) && pill.kind!=kind)
                studioRetargetFrom[pill.kind]=placed.left+pill.left*strip.Scale();
        if(!studioRetargetFrom.empty())studioRetargetProgress=0;
    }
    if (peer) peer->CloseForPeer();
    if (beforeStudioOpen) beforeStudioOpen();
}

void BarWidgets::RememberStudioAnchor(size_t& index) {
    const auto rest=RestAnchor(pills[index]);
    if (rest.top!=studioRestAnchor.top || rest.bottom!=studioRestAnchor.bottom) {
        studioAnchor=studioRestAnchor=rest;
        studioSeamProgress=1;
    }
}

void BarWidgets::StartStudioMotion(size_t& index) {
    // Reverse the same surface in place. ResetElasticPose and Place
    // would expose its whole backing before the new region was applied.
    opened=int(index);
    folding=preview=awayRetraction=false;
    awaySince=0;
    studioSpring.Target(true,style::Animations());
    if(!style::Animations())StudioMotion(1);
    SetTimer(strip.Handle(),kOutside,80,nullptr);
}

void BarWidgets::Open(size_t index, const RECT* pressedSource) {
    if (index >= pills.size()) return;
    if(pills[index].kind=="more"){ChangePage(1);return;}
    const auto kind=pills[index].kind;
    const bool studio=Studio();
    card.SetSmoothViewport(studio);
    const bool same=card.Visible() && (studio ? studioKind==kind : opened==int(index));
    const bool reverse=studio && folding && same;
    if (reverse) {
        const auto rest=RestAnchor(pills[index]);
        if(rest.top==studioRestAnchor.top && rest.bottom==studioRestAnchor.bottom && studioHeight==StudioHeight(kind)){
            StartStudioMotion(index);
            FrameClock::Instance().Run(this,[this](double dt){return Step(dt);});
            return;
        }
    }
    // Preserve the press seam before close callbacks can repack the strip. The
    // endpoint is always based on the saved compact lane, never on that seam.
    const RECT pressed=pressedSource?*pressedSource:CompactInkArea(pills[index]);
    if (studio && !same) {
        RetargetStudioPill(kind);
        const auto target=std::find_if(pills.begin(),pills.end(),[&](const auto& pill){return pill.kind==kind;});
        if (target==pills.end()) return;
        index=size_t(target-pills.begin());
        if (card.Visible()) card.Hide();
        mediaCoverBitmap.Reset();
        mediaCoverSource.Reset();
        mediaCoverContext = nullptr; // retire the old HWND pose, keep its reservation until B publishes
        studioKind=kind;
        studioAnchor=pressed;
        studioRestAnchor=RestAnchor(*target);
        studioSeamProgress=0;
    }
    if (studio && same) {
        RememberStudioAnchor(index);
    }
    studioCard=studio;preview=false;awayRetraction=false;awaySince=0;
    PlaceStudioBounds(index, kind, pressed);
    PositionStudioCard(kind, same, reverse);
}

void BarWidgets::PlaceCard(size_t index) {
    // Use actual HWND dimensions. A lower widget card may extend over the app row above,
    // never toward the status/tray controls, including when the status width changes.
    RECT current{};
    if (top || index >= pills.size() || !GetWindowRect(card.Handle(), &current)) return;
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(MonitorFromRect(&placed, MONITOR_DEFAULTTONEAREST), &info)) return;
    const LONG w = current.right - current.left, h = current.bottom - current.top;
    const LONG centre = placed.left + LONG(std::lround((pills[index].left + pills[index].width / 2) * strip.Scale()));
    const LONG maxRight = std::min(info.rcWork.right, placed.right);
    const LONG x = std::clamp(centre - w / 2, info.rcWork.left, std::max(info.rcWork.left, maxRight - w));
    const LONG gap = LONG(std::ceil(8 * strip.Scale()));
    const LONG y = std::clamp(cardBelow ? placed.bottom + gap : placed.top - h - gap,
                              info.rcWork.top, std::max(info.rcWork.top, info.rcWork.bottom - h));
    if (current.left != x || current.top != y) card.Place(x, y, w, h);
}

void BarWidgets::Fold() {
    preview=false;awaySince=0;
    KillTimer(strip.Handle(),kHover);
    KillTimer(strip.Handle(), kOutside);
    if (opened < 0 && !folding) return;
    if (!card.Visible() || !style::Animations()) {
        opened = -1;
        folding = false;
        if (card.Visible()) card.Hide();
        mediaCoverBitmap.Reset();
        mediaCoverSource.Reset();
        mediaCoverContext = nullptr;
        ClearStudioFootprint();
        Render();
        return;
    }
    if(folding)return;
    folding = true;
    if(studioCard) {
        const bool rested=!studioSpring.moving;
        studioSpring.Target(false,style::Animations());
        if(rested)studioSpring.velocity=0; // don't grow once more after the user's close
    }
    unfold.Start(0, .2, 1);
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
}

bool BarWidgets::Step(double seconds) {
    unfold.Step(seconds);
    const float v = std::clamp(unfold.value, 0.f, 1.f);
    // Grows out of the pill's edge: from the bottom for the dock, from the top for the top bar.
    if (studioCard) {
        const double elapsed=companion_motion::UpperDelta(seconds,style::Pace());
        studioSpring.Step(elapsed);
        studioSeamProgress=std::min(1.,studioSeamProgress+elapsed/.095);
        const bool releasingNeighbours=studioRetargetProgress<1;
        if(releasingNeighbours){
            studioRetargetProgress=std::min(1.,studioRetargetProgress+elapsed/.14);
            if(studioRetargetProgress>=1)studioRetargetFrom.clear();
        }
        // At the seam, hand the face back to the original capsule. Painting spring
        // undershoot on a second HWND would show its glass over the capsule or crop it.
        const bool handOff=folding && studioSpring.value<=0 && studioSpring.Ink()<=.01 && studioSeamProgress>=1;
        if (!handOff) {
            const RECT previous=studioFootprint;
            StudioMotion(float(folding?std::max(0.,studioSpring.value):studioSpring.value));
            if(releasingNeighbours && EqualRect(&previous,&studioFootprint))ApplyStudioReflow();
            if(studioSpring.moving || releasingNeighbours || (folding && studioSeamProgress<1))return true;
        }
        if (folding) studioSpring.Rest(0);
    } else {
        card.SetContentMotion(v, .86f + .14f * v, .5f, cardBelow ? 0.f : 1.f, (1 - v) * (cardBelow ? -10.f : 10.f));
        if (unfold.Moving()) return true;
    }
    if (folding) {
        folding = false;
        opened = -1;
        card.Hide();
        ClearStudioFootprint();
        Render();
    }
    return false;
}

void BarWidgets::DrawStudioLayer(const std::string& kind, ID2D1DeviceContext*& context) {
    if (studioCardOpacity>.005f) {
        const bool fade=studioCardOpacity<.995f;
        if (fade) {
            auto layer=D2D1::LayerParameters1();
            layer.opacity=studioCardOpacity;
            context->PushLayer(layer,nullptr);
        }
        StudioContent(context,kind);
        if (fade) context->PopLayer();
    }
    if (studioCompactOpacity>.005f && studioPose.w>0 && studioPose.h>0) {
        // This is the original compact text and icon on the card's only
        // glass face. Cancel the viewport scale so they don't stretch.
        const float sx=studioPose.w/studioWidth, sy=studioPose.h/studioHeight;
        const float width=std::min(studioCompactWidth,studioPose.w);
        const float h=std::min(height,studioPose.h);
        D2D1_MATRIX_3X2_F base{};
        context->GetTransform(&base);
        context->SetTransform(D2D1::Matrix3x2F::Scale(1/sx,h/height/sy)*
                              D2D1::Matrix3x2F::Translation((studioPose.w-width)*.5f/sx,0)*base);
        auto layer=D2D1::LayerParameters1();
        layer.opacity=studioCompactOpacity;
        layer.contentBounds={0,0,width,height};
        context->PushLayer(layer,nullptr);
        DrawCompactFace(context,size_t(opened),Pill{kind,0,width},false);
        context->PopLayer();
        context->SetTransform(base);
    }
    return;
}

void BarWidgets::DrawCpuHistory(ID2D1DeviceContext*& context) {
    // The last 80 s of CPU use.
    if (cpuHistory.size() > 1) {
        Com<ID2D1SolidColorBrush> brush;
        const D2D1_COLOR_F ink = material::Text();
        context->CreateSolidColorBrush(D2D1::ColorF(ink.r, ink.g, ink.b, .8f), brush.Put());
        const float left = 150, right = kCardWidth - 18, bottom = 70, span = 30;
        for (size_t i = 1; brush && i < cpuHistory.size(); ++i) {
            float x0 = left + (right - left) * float(i - 1) / 39, x1 = left + (right - left) * float(i) / 39;
            context->DrawLine(D2D1::Point2F(x0, bottom - span * float(cpuHistory[i - 1] / 100)), D2D1::Point2F(x1, bottom - span * float(cpuHistory[i] / 100)),
                              brush.Get(), 1.6f);
        }
    }
}

void BarWidgets::DrawCardMedia(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& foot,
    auto& label) {
    const auto& media = Media();
    label(loc::T(L"미디어"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    if (media.active && media.cover) {
        if (mediaCoverSource.Get() != media.cover.Get() || mediaCoverContext != context) {
            mediaCoverSource = media.cover;
            mediaCoverContext = context;
            mediaCoverBitmap.Reset();
            context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, mediaCoverBitmap.Put());
        }
    } else {
        mediaCoverBitmap.Reset();
        mediaCoverSource.Reset();
        mediaCoverContext = nullptr;
    }
    if (mediaCoverBitmap) draw::Cover(context, mediaCoverBitmap.Get(), D2D1::RectF(18, 38, 64, 84), 10);
    const float left = mediaCoverBitmap ? 73.f : 18.f;
    label(!media.active ? loc::T(L"재생 중인 미디어 없음") : media.title.empty() ? loc::T(L"미디어") : media.title,
          17, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left, 36, kCardWidth - 18, 65), material::Text());
    if (media.active) {
        label(media.artist, 12, DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(left, 66, kCardWidth - 18, 88), material::Muted());
        if (media.canPlay) label(loc::T(media.playing ? L"일시정지" : L"재생"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, foot, material::Text());
    }
}

void BarWidgets::DrawWeatherCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
    const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& text, auto& label) {
    WeatherReport report;
    const bool known = Weather::Instance().Current(report);
    std::wstring place = Weather::Instance().PlaceName();
    label(place.empty() ? loc::T(L"날씨") : place, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    if (known) {
        swprintf(text, 96, L"%d°", int(std::lround(report.temperature)));
        label(text, 32, DWRITE_FONT_WEIGHT_BOLD, big, material::Text());
        WeatherMark(context, report.code, report.day, D2D1::Point2F(kCardWidth - 50, 54), 46);
        swprintf(text, 96, L"%ls · %ls %d%%", report.summary.c_str(), loc::T(L"비").c_str(), report.rainPercent);
        label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, material::Muted());
    } else {
        std::wstring problem = Weather::Instance().Problem();
        label(problem.empty() ? loc::T(L"날씨를 읽는 중") : problem, 13, DWRITE_FONT_WEIGHT_NORMAL, big, material::Muted());
    }
    label(loc::T(L"날씨 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, material::Muted());
}

void BarWidgets::DrawFocusCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
    const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& label) {
    activity::Item item;
    const bool running = Focus(item);
    label(running ? loc::T(item.title) : loc::T(L"집중"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    label(running ? Minutes(item.seconds) : L"25:00", 32, DWRITE_FONT_WEIGHT_BOLD, big, material::Text());
    if (running && item.total > 0) {
        const D2D1_RECT_F track = D2D1::RectF(18, 82, kCardWidth - 18, 88);
        Round(context, track, 3, material::Wash(.14f));
        Round(context, D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * float(1 - item.seconds / item.total), track.bottom), 3,
              material::Text());
    } else {
        label(loc::T(L"25분 동안 한 가지에만"), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, material::Muted());
    }
    label(running ? loc::T(L"눌러서 끝내기") : loc::T(L"눌러서 시작"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, material::Muted());
}

void BarWidgets::DrawBatteryCard(ID2D1DeviceContext*& context, const D2D1_RECT_F& head, const D2D1_RECT_F& big,
    const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& text, auto& label) {
    label(loc::T(L"배터리"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    swprintf(text, 96, L"%d%%", std::max(battery, 0));
    label(text, 30, DWRITE_FONT_WEIGHT_BOLD, big, material::Text());
    // The level as a bar.
    const D2D1_RECT_F track = D2D1::RectF(120, 48, kCardWidth - 18, 60);
    Round(context, track, 6, material::Wash(.14f));
    Round(context, D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * std::max(battery, 0) / 100.f, track.bottom), 6,
          battery >= 0 && battery < 20 && !charging ? Rgb(colour::kBarLowBatteryRed) : material::Text());
    if (charging) label(loc::T(L"충전 중"), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, material::Muted());
    else if (batteryMinutes > 0) {
        swprintf(text, 96, loc::T(L"%d시간 %d분 남음").c_str(), batteryMinutes / 60, batteryMinutes % 60);
        label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, material::Muted());
    }
    label(loc::T(L"전원 설정 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, material::Muted());
}

void BarWidgets::DrawWorldCard(const D2D1_RECT_F& head, const D2D1_RECT_F& big, const D2D1_RECT_F& line,
    const D2D1_RECT_F& foot, auto& text, auto& label) {
    SYSTEMTIME there{};
    double hours = 0;
    const bool known = TimeIn(zone, there, hours);
    label(zoneLabel, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    label(known ? Clock(there) : L"—", 32, DWRITE_FONT_WEIGHT_BOLD, big, White());
    if (known) {
        swprintf(text, 96, L"%d. %d. %d · %ls%+.1f%ls", there.wYear, there.wMonth, there.wDay, loc::T(L"여기와 ").c_str(), hours, loc::T(L"시간").c_str());
        label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
    }
    label(loc::T(L"달력 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
}

void BarWidgets::DrawReminderCard(const D2D1_RECT_F& head, const D2D1_RECT_F& big, const D2D1_RECT_F& line, const D2D1_RECT_F& foot, auto& label) {
    auto items = google_tasks::List();
    label(google_tasks::Connected() ? loc::T(L"리마인더 · Google Tasks") : loc::T(L"리마인더"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
    if (items.empty()) {
        label(loc::T(L"할 일 없음"), 22, DWRITE_FONT_WEIGHT_BOLD, big, White());
    } else {
        label(items[0].title, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(18, 38, kCardWidth - 18, 66), White());
        if (items.size() > 1) {
            std::wstring second = items.size() > 2 ? loc::Fill(L"{} 외 {}개", {items[1].title, std::to_wstring(items.size() - 2)}) : items[1].title;
            label(second, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
        }
    }
    label(loc::T(L"눌러서 리마인더 추가"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
}

void BarWidgets::DrawCardContents(const std::string& kind, ID2D1DeviceContext*& context) {
    const D2D1_RECT_F head = D2D1::RectF(18, 14, kCardWidth - 18, 32);
    const D2D1_RECT_F big = D2D1::RectF(18, 34, kCardWidth - 18, 74);
    const D2D1_RECT_F line = D2D1::RectF(18, 78, kCardWidth - 18, 96);
    const D2D1_RECT_F foot = D2D1::RectF(18, kCardHeight - 30, kCardWidth - 18, kCardHeight - 12);
    wchar_t text[96];
    auto label = [&](const std::wstring& value, float size, DWRITE_FONT_WEIGHT weight, const D2D1_RECT_F& at, D2D1_COLOR_F colour) {
        draw::Label(context, value, size, weight, Align::Leading, at, colour, false);
    };
    if (kind == "storage" || kind == "uptime") {
        const bool disk=kind=="storage";
        label(loc::T(disk?L"시스템 드라이브":L"시스템 가동 시간"),12,DWRITE_FONT_WEIGHT_SEMI_BOLD,head,material::Muted());
        label(PillText(kind),29,DWRITE_FONT_WEIGHT_BOLD,big,material::Text());
        if(disk && diskTotal){
            swprintf(text,96,L"%.1f / %.1f GiB",double(diskTotal-diskFree)/1073741824.,double(diskTotal)/1073741824.);
            label(text,13,DWRITE_FONT_WEIGHT_NORMAL,line,material::Muted());
        }else if(!disk) label(loc::T(L"부팅 후 경과 시간"),13,DWRITE_FONT_WEIGHT_NORMAL,line,material::Muted());
        label(loc::T(disk?L"저장 공간 설정":L"작업 관리자 열기"),12,DWRITE_FONT_WEIGHT_SEMI_BOLD,foot,material::Text());
    } else if (kind == "media") {
        DrawCardMedia(context, head, foot, label);
    } else if (kind == "system") {
        label(loc::T(L"시스템"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
        swprintf(text, 96, L"CPU %d%%", int(cpu + .5));
        label(text, 28, DWRITE_FONT_WEIGHT_BOLD, big, White());
        swprintf(text, 96, L"%ls %.1f / %.1f GB (%d%%)", loc::T(L"메모리").c_str(), memoryUsedGb, memoryTotalGb, int(memory + .5));
        label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
        DrawCpuHistory(context);
        label(loc::T(L"작업 관리자 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
    } else if (kind == "weather") {
        DrawWeatherCard(context, head, big, line, foot, text, label);
    } else if (kind == "battery") {
        DrawBatteryCard(context, head, big, line, foot, text, label);
    } else if (kind == "reminders") {
        DrawReminderCard(head, big, line, foot, label);
    } else if (kind == "world") {
        DrawWorldCard(head, big, line, foot, text, label);
    } else {
        DrawFocusCard(context, head, big, line, foot, label);
    }
}

void BarWidgets::RenderCard() {
    if (opened < 0 || opened >= int(pills.size())) return;
    const std::string kind = pills[opened].kind;
    card.Draw([&](ID2D1DeviceContext* context) {
        if (studioCard) {
            return DrawStudioLayer(kind, context);
        }
        DrawCardContents(kind, context);
    });
}

bool BarWidgets::ReadWorld(SYSTEMTIME& local,double& diff) const {return TimeIn(zone,local,diff);}
bool BarWidgets::Studio() const {return top && style::companionBar;}
void BarWidgets::SnapshotForecast(){
    auto& source=Weather::Instance();studioHasForecast=source.Current(studioForecast);studioPlace=source.PlaceName();studioIssue=source.Problem();
}
bool BarWidgets::ReadForecast(WeatherReport& r) const {
    if(probe && probeWeather){r=*probeWeather;return true;}
    if(Studio()){if(studioHasForecast)r=studioForecast;return studioHasForecast;}
    return Weather::Instance().Current(r);
}
bool BarWidgets::WithinStudio(POINT p) const {
    RECT a=studioAnchor;InflateRect(&a,2,3);
    return PtInRect(&a,p)||card.ElasticContains(p);
}
void BarWidgets::TrackStudio(POINT p,ULONGLONG now){
    if(!preview || folding)return;
    if(WithinStudio(p)){awaySince=0;return;}
    if(!awaySince)awaySince=now;else if(now-awaySince>240){Fold();awayRetraction=true;}
}
float BarWidgets::StudioHeight(const std::string& kind) const {
    if(reference_local::Handles(kind))return reference_local::Height(kind);
    if (kind == "system") return 248;
    if(kind=="weather"){WeatherReport r;if(ReadForecast(r))return 114.f+27*r.days.size()+20;return 102;}
    if(kind=="ai-usage"){
        size_t n = std::max<size_t>(1, ai_usage::Snapshot().size());
        return 54.f + float(n) * 92.f + 12.f;
    }
    if(kind=="reminders"){
        size_t n = std::clamp<size_t>(google_tasks::List().size(), 1, 6);
        return 54.f + float(n) * 32.f + 18.f;
    }
    if(kind=="focus")return 255;
    if(kind=="world")return 296;
    if(kind=="media")return 126;
    return 144;
}
void BarWidgets::StudioMotion(float v){
    const float scale=card.Scale();
    const double blend=studioSeamProgress*studioSeamProgress*(3.-2.*studioSeamProgress);
    const auto seam=[&](LONG a,LONG b){return float(a+(b-a)*blend);};
    const float sourceLeft=seam(studioAnchor.left,studioRestAnchor.left);
    const float sourceRight=seam(studioAnchor.right,studioRestAnchor.right);
    const float left=(sourceLeft-studioBox.left)/scale,cw=(sourceRight-sourceLeft)/scale;
    studioPose=companion_motion::Panel(v,left,cw,(studioAnchor.bottom-studioAnchor.top)/scale,(studioBox.right-studioBox.left)/scale,studioHeight);
    studioCompactWidth=cw;
    card.ElasticPose(studioPad+studioPose.x,studioPose.y,studioPose.w,studioPose.h,studioWidth,studioHeight,16);
    const bool wasCompact=studioCompactOpacity>.005f;
    const float previousInk=studioCardOpacity;
    studioCardOpacity=float(studioSpring.Ink());
    studioCompactOpacity=companion_motion::CompactInk(v,studioCardOpacity);
    card.SetContentMotion(1,1,0,0,0);
    if (card.Visible()) {
        if (wasCompact || studioCompactOpacity>.005f || previousInk!=studioCardOpacity) RenderCard();
        PublishStudioFootprint();
    }
}

bool BarWidgets::CardMessage(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    if ((message==WM_KEYDOWN || message==WM_SYSKEYDOWN) && w==VK_ESCAPE && card.Visible()) {
        Fold();
        return true;
    }
    if (peer && Studio() && message == WM_LBUTTONDOWN && opened >= 0) {
        // Surface delivered inverse-mapped design pixels. Reapply the viewport
        // pose before handing the top seam to the real strip's drag handler.
        POINT at{
            LONG(std::lround((studioPad+studioPose.x)*card.Scale()+GET_X_LPARAM(l)*studioPose.w/studioWidth)),
            LONG(std::lround(studioPose.y*card.Scale()+GET_Y_LPARAM(l)*studioPose.h/studioHeight))};
        ClientToScreen(card.Handle(), &at);
        if (HitWidget(at) == opened) {
            ScreenToClient(strip.Handle(), &at);
            return DragMessage(message,w,MAKELPARAM(at.x,at.y));
        }
    }
    if(studioCard && opened>=0 && size_t(opened)<pills.size() && studioSpring.Ink()>=.8){
        if(message==WM_MOUSEWHEEL && reference_local::Handles(pills[opened].kind)){
            reference_local::Wheel(pills[opened].kind,GET_WHEEL_DELTA_WPARAM(w)<0?1:-1);
            RenderCard();return true;
        }
    }
    if(studioCard && message==WM_MOUSEMOVE){
        if(awayRetraction && folding && opened>=0){Open(size_t(opened));preview=true;}
        awaySince=0;return true;
    }
    if (message == WM_LBUTTONUP) {
        if(studioCard && StudioPress(GET_X_LPARAM(l)/card.Scale(),GET_Y_LPARAM(l)/card.Scale()))return true;
        PressCard();
        return true;
    }
    return false;
}

void BarWidgets::PressCard() {
    if (opened < 0 || opened >= int(pills.size()) || (probe && pills[opened].kind != "media")) return;
    const std::string kind = pills[opened].kind;
    if (kind == "media") {
        const auto& media = Media();
        if (media.active && media.canPlay && toggleMedia) { toggleMedia(); Render(); RenderCard(); }
        return;
    }
    Fold();
    if (kind == "storage") shell::Open(L"ms-settings:storagesense");
    else if (kind == "system" || kind == "uptime") ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
    else if (kind == "weather") shell::Open(L"shell:AppsFolder\\Microsoft.BingWeather_8wekyb3d8bbwe!App");
    else if (kind == "battery") shell::Open(L"ms-settings:batterysaver");
    else if (kind == "reminders") {
        if (google_tasks::PromptAdd(strip.Handle())) {
            Measure();
            Place();
        }
    } else if (kind == "world") {
        if (openCalendar) openCalendar();
    } else {
        activity::Item item;
        if (Focus(item)) activity::oriel::StopCountdown();
        else activity::oriel::StartCountdown(25 * 60, true);
        Measure();
        Place();
    }
}

void BarWidgets::CheckWorldRate(auto& expect, auto& topBar, auto& captured, auto& stripSource, auto& weatherSource) {
    topBar.Open(weatherSource);
    FrameClock::Instance().Stop(&topBar);
    expect(stripSource("world",true) && stripSource("weather",false),
           "retargeting to Weather returns World and transfers the actual source region immediately");
    if(style::Animations()){
        const double rate=std::max(.01, companion_motion::UpperDelta(1, style::Pace()));
        topBar.Step(.04/rate);
        expect(topBar.studioCompactOpacity>.85f && topBar.studioCardOpacity<.02f &&
               stripSource("weather",false) && captured(L"single-weather-leading"),
               "Weather leading face carries the original icon and label on the card, not an extra capsule");
        topBar.Step(.43/rate);
        const auto open=topBar.studioFootprint;
        topBar.Fold();
        FrameClock::Instance().Stop(&topBar);
        topBar.Step(.012/rate);
        expect(topBar.studioFootprint.top==open.top && topBar.studioFootprint.bottom<=open.bottom,
               "the first owned Weather close frame moves inward, not back outward");
        topBar.Step(.048/rate);
        const RECT turning=topBar.studioFootprint;
        RECT backingBefore{},backingAfter{};
        GetWindowRect(topBar.card.Handle(),&backingBefore);
        const double speed=topBar.studioSpring.velocity;
        topBar.Open(weatherSource);
        FrameClock::Instance().Stop(&topBar);
        GetWindowRect(topBar.card.Handle(),&backingAfter);
        expect(stripSource("weather",false) && topBar.card.Visible() &&
               EqualRect(&turning,&topBar.studioFootprint) &&
               EqualRect(&backingBefore,&backingAfter) && speed==topBar.studioSpring.velocity,
               "a rapid close reversal keeps the actual Weather region, backing, and velocity");
        topBar.Step(.43/rate);
    }
    SendMessageW(topBar.card.Handle(),WM_KEYDOWN,VK_ESCAPE,0);
    FrameClock::Instance().Stop(&topBar);
    if(style::Animations())topBar.Step(.35/std::max(.01, companion_motion::UpperDelta(1, style::Pace())));
    expect(stripSource("weather",true) && !topBar.card.Visible(),
           "direct Escape on the Weather HWND hands the real painted and clickable capsule back to the strip");
}

void BarWidgets::CheckWorldColor(auto& expect, auto& topBar, auto& settleUpper, auto& choose) {
    topBar.kinds={"world"};
    topBar.Place();
    expect(settleUpper(), "upper widget strip finishes arriving before color capture");
    RECT stripBounds{};
    GetClientRect(topBar.strip.Handle(), &stripBounds);
    COLORREF compactColor=CLR_INVALID, expandedColor=CLR_INVALID;
    const auto pngColor=[](const std::wstring& path,int y) -> COLORREF {
        Com<IWICBitmapDecoder> decoder;Com<IWICBitmapFrameDecode> frame;Com<IWICFormatConverter> rgb;
        auto* wic=Graphics::Instance().Wic();
        UINT w=0,h=0;BYTE color[4]{};
        if(!wic || FAILED(wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.Put())) ||
           FAILED(decoder->GetFrame(0,frame.Put())) || FAILED(frame->GetSize(&w,&h)) || !w || y<0 || UINT(y)>=h ||
           FAILED(wic->CreateFormatConverter(rgb.Put())) || FAILED(rgb->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,
               WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeMedianCut)))return CLR_INVALID;
        const WICRect at{int(w/2),y,1,1};
        if(FAILED(rgb->CopyPixels(&at,4,4,color)))return CLR_INVALID;
        return RGB(color[2],color[1],color[0]);
    };
    const auto compactPng=DataFolder()+L"\\studio-dock-palette-compact.png";
    const auto expandedPng=DataFolder()+L"\\studio-dock-palette-expanded.png";
    const bool compactShot = companion_capture::Save(topBar.strip.Handle(), stripBounds,
        compactPng, colour::kCaptureGround);
    RECT cardBounds{};
    bool expandedShot = false;
    if (choose("world") && topBar.card.VisibleFootprint(cardBounds)) {
        MapWindowPoints(nullptr, topBar.card.Handle(), reinterpret_cast<POINT*>(&cardBounds), 2);
        expandedShot = companion_capture::Save(topBar.card.Handle(), cardBounds,
            expandedPng, colour::kCaptureGround);
    }
    // Compare the actual saved surfaces rather than two racy desktop GetPixel reads.
    if(compactShot)compactColor=pngColor(compactPng,int(std::lround(4*topBar.strip.Scale())));
    if(expandedShot)expandedColor=pngColor(expandedPng,int(std::lround((topBar.studioHeight-8)*topBar.card.Scale())));
    expect(compactShot && expandedShot && compactColor==RGB(0xB4,0xC7,0xD9) &&
           expandedColor==compactColor, "compact and expanded widget pixels share the configured dock color");
    topBar.Fold();
    expect(settleUpper(), "upper widget finishes folding before resetting palette");
}

void BarWidgets::CheckWorldLayout(auto& expect, auto& topBar, auto& captured) {
    const auto sourceIndex=[&](std::string_view id) {
        for(size_t i=0;i<topBar.pills.size();++i)if(topBar.pills[i].kind==id)return i;
        return topBar.pills.size();
    };
    // Inspect the actual rounded Win32 regions, not just the renderer's flags.
    // The popup is a separate native surface and the old pill must have no region.
    const auto stripSource=[&](std::string_view id,bool owns) {
        const auto i=sourceIndex(id);
        if(i==topBar.pills.size())return false;
        const RECT area=topBar.CompactInkArea(topBar.pills[i]);
        POINT at{(area.left+area.right)/2,(area.top+area.bottom)/2};
        ScreenToClient(topBar.strip.Handle(),&at);
        HRGN region=CreateRectRgn(0,0,0,0);
        if(!region)return false;
        const bool valid=GetWindowRgn(topBar.strip.Handle(),region)!=ERROR;
        const bool actual=PtInRegion(region,at.x,at.y)!=FALSE;
        DeleteObject(region);
        return valid && actual==owns && topBar.StripPaints(topBar.pills[i])==owns;
    };
    expect(stripSource("world",false) && stripSource("weather",true),
           "settled World alone owns the native plate, old compact World has no strip region");
    const auto weatherSource=sourceIndex("weather");
    if(weatherSource<topBar.pills.size()){
        CheckWorldRate(expect, topBar, captured, stripSource, weatherSource);
    }else expect(false,"the native ownership fixture has a Weather source");
}

void BarWidgets::CheckSystemStrip(auto& expect, RECT& work, RECT& laneRect, auto& bar, auto& sample, int& actions,
    auto& pump) {
    // A narrow lane drops pills from the far end.
    laneRect.left = laneRect.right - 160;
    bar.Place();
    expect(bar.pills.size() >= 1 && bar.pills.size() < 5 && bar.pills[0].kind == "system", "a narrow lane keeps the first pills");
    laneRect.left = work.left + 200;
    bar.Place();
    for (size_t i = 0; i < bar.pills.size(); ++i) {
        bar.Open(i);
        pump(500);
        expect(bar.card.Visible() && bar.opened == int(i), ("card opens: " + bar.pills[i].kind).c_str());
        SaveProbeWindow(bar.card.Handle(), DataFolder() + L"\\native-bar-card-" + std::wstring(bar.pills[i].kind.begin(), bar.pills[i].kind.end()) + L".png");
    }
    expect(bool(sample.cover), "media fixture includes cover artwork");
    expect(bar.opened == 5 && bar.PillText("media") == sample.title, "current track uses the shared media state");
    bar.PressCard();
    expect(actions == 1 && !sample.playing, "playing media can pause without closing its card");
    bar.PressCard();
    expect(actions == 2 && sample.playing, "paused media can resume");
    sample.canPlay = false;
    sample.title = L"Next track";
    bar.MediaChanged();
    expect(bar.opened == 5 && bar.PillText("media") == L"Next track", "track event updates the open widget without another session");
    bar.PressCard();
    sample.active = false;
    bar.PressCard();
    expect(actions == 2 && bar.PillText("media") == loc::T(L"미디어"), "unavailable and idle sessions never send a command");
    bar.Fold();
    pump(900);
    expect(!bar.card.Visible() && bar.opened < 0, "the card folds");
    bar.Hide();
    expect(!bar.strip.Visible(), "hiding hides the strip");
}

void BarWidgets::CheckNeighborMotion(auto& expect, auto& topBar) {
    const auto& first = topBar.pills[0];
    const auto& second = topBar.pills[1];
    auto* samples = new std::vector<CompactInkSample>{
        {first.kind, topBar.CompactInkArea(first), .10},
        {second.kind, topBar.CompactInkArea(second), .90}};
    LRESULT ignored = 0;
    topBar.Message(kInkMessage, 1, reinterpret_cast<LPARAM>(samples), ignored);
    expect(topBar.Ink(0, 1).r == 1.f && topBar.Ink(1, 1).r == D2D1::ColorF(colour::kDarkInk).r,
           "neighboring top widgets use independent dock ink against dark and light samples");
    topBar.compactDarkInk.clear();
}

void BarWidgets::CheckRetraction(auto& expect, auto& topBar, auto& it, const double& rate, auto& phaseImage) {
    FrameClock::Instance().Stop(&topBar);
    topBar.Step(.40/rate);
    topBar.Fold();
    FrameClock::Instance().Stop(&topBar);
    int retractFrames = 0;
    while (topBar.card.Visible() && retractFrames < 28) {
        topBar.Step(.01/rate);
        ++retractFrames;
    }
    HRGN closingRegion = CreateRectRgn(0,0,0,0);
    expect(retractFrames>4 && retractFrames<26 && !topBar.card.Visible() && topBar.strip.Visible() &&
           topBar.opened<0 && !topBar.folding, "closing hands off to the capsule before drawing a spring undershoot");
    expect(closingRegion && GetWindowRgn(topBar.card.Handle(), closingRegion)==NULLREGION,
           "the departing window has no drawable Win32 viewport to leave a black rectangle");
    if (closingRegion) DeleteObject(closingRegion);
    expect(phaseImage(L"closed"), "capture the last frame with the compact-only handoff");
    topBar.Open(size_t(it-topBar.pills.begin()));
    FrameClock::Instance().Stop(&topBar);
    RECT reopened{};
    expect(topBar.card.VisibleFootprint(reopened) && !IsRectEmpty(&reopened),
           "reopening always reconstructs the rounded viewport after retirement");
}

void BarWidgets::CaptureStudioCrest(auto& expect, auto& topBar, auto& it) {
    if(it!=topBar.pills.end()){
        topBar.focusMinutes=15;topBar.Open(size_t(it-topBar.pills.begin()));
        FrameClock::Instance().Stop(&topBar);
        const double rate=std::max(.01, companion_motion::UpperDelta(1, style::Pace()));
        RECT compact{},first{},crest{},rest{};topBar.card.VisibleFootprint(compact);
        RECT canvas{};GetClientRect(topBar.card.Handle(),&canvas);
        auto phaseImage=[&](const std::wstring& file){
            return companion_capture::Save(topBar.card.Handle(),canvas,DataFolder()+L"\\studio-phase-"+file+L".png");};
        topBar.Step(.06/rate);topBar.card.VisibleFootprint(first);
        expect(phaseImage(L"060"),"capture the leading surface before its controls");
        expect(first.top==compact.top && first.bottom>compact.bottom && topBar.studioSpring.Ink()<.02,"first live popover frame grows from the anchored edge without exposing controls");
        topBar.Step(.10/rate);topBar.card.VisibleFootprint(crest);
        expect(phaseImage(L"160"),"capture the stretch crest with a fixed seam");
        expect(crest.bottom>topBar.studioBox.bottom && topBar.studioSpring.Ink()>.65,"actual widget HWND footprint overshoots its resting edge");
        bool neighboursClear = true;
        for (size_t j=0; j<topBar.pills.size(); ++j) {
            if (int(j)==topBar.opened) continue;
            const RECT pill=topBar.CompactInkArea(topBar.pills[j]);
            RECT overlap{};
            neighboursClear &= !IntersectRect(&overlap, &pill, &crest);
        }
        expect(neighboursClear, "the outward spring moves real sibling capsules clear of the expanded footprint");
        RECT hwnd{};GetWindowRect(topBar.card.Handle(),&hwnd);
        int xx=int(crest.left-hwnd.left+131*(crest.right-crest.left)/topBar.studioWidth);
        int yy=int(crest.top-hwnd.top+112*(crest.bottom-crest.top)/topBar.studioHeight);
        SendMessageW(topBar.card.Handle(),WM_LBUTTONUP,0,MAKELPARAM(xx,yy));
        expect(topBar.focusMinutes==50,"input targets the visible 50-minute control even during stretch");
        topBar.Step(.28/rate);topBar.card.VisibleFootprint(rest);
        expect(phaseImage(L"400"),"capture the settled face on the same matte");
        expect(std::abs(rest.bottom-topBar.studioBox.bottom)<=1 && rest.bottom<crest.bottom,"unfold settles exactly on the design size");
        topBar.Fold();FrameClock::Instance().Stop(&topBar);topBar.Step(.065/rate);
        double v=topBar.studioSpring.value;topBar.awayRetraction=true;SendMessageW(topBar.card.Handle(),WM_MOUSEMOVE,0,MAKELPARAM(30,14));
        expect(!topBar.folding && topBar.studioSpring.goal==1 && std::abs(v-topBar.studioSpring.value)<.001,"pointer reentry reverses an in-flight dismissal without jumping");
        CheckRetraction(expect, topBar, it, rate, phaseImage);
    }
}

void BarWidgets::PumpWidgetFrames(DWORD& milliseconds) {
    ULONGLONG until = GetTickCount64() + milliseconds;
    MSG msg;
    while (GetTickCount64() < until) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
        Sleep(10);
    }
}

void BarWidgets::CheckWidgetKinds(auto& expect) {
    auto kinds = SplitKinds(L"System, weather;; nonsense,focus,system ,world,battery");
    expect(kinds.size() == 5 && kinds[0] == "system" && kinds[4] == "battery", "the list keeps known kinds once, in order");
    expect(SplitKinds(L"uptime,storage,storage").size()==2, "uptime and system storage can be pinned independently");
    expect(SplitKinds(L"media,media;MEDIA").size() == 1, "opt-in media is recognized and deduplicated");
    expect(SplitKinds(L"").empty(), "an empty list shows nothing");
    SYSTEMTIME there;
    double hours = 0;
    expect(TimeIn(L"UTC", there, hours), "UTC is found");
    expect(!TimeIn(L"No Such Zone", there, hours), "an unknown zone is refused");
}

void BarWidgets::CheckFocusCard(auto& expect, auto& topBar) {
    if(style::Animations()){
        // Step only our isolated widget window; do not move or click the user's real cursor.
        auto it=std::find_if(topBar.pills.begin(),topBar.pills.end(),[](const Pill& p){return p.kind=="focus";});
        CaptureStudioCrest(expect, topBar, it);
    }
    topBar.probeWeather=nullptr;
    // Old saved IDs may remain on disk. They must not produce a placeholder, change a local lane,
    // or select a provider. This exercises the exact filter called when opening either widget strip.
    expect(SplitKinds(L"github,stripe,claude,codex,ai_limits,polar-chart,plausible",true).empty(),
           "retired external widget selections produce no chips");
    expect(SplitKinds(L"github,weather,calendar,claude,todo,world",true)==std::vector<std::string>{"weather","calendar","todo","world"},
           "mixed saved lanes preserve the local widgets and their order");
}

void BarWidgets::CheckRestingStrip(auto& expect, auto& topBar, auto& weatherPill) {
    if(weatherPill!=topBar.pills.end()){
        const int weatherIndex=int(weatherPill-topBar.pills.begin());
        const LPARAM xy=MAKELPARAM(int((weatherPill->left+weatherPill->width/2)*topBar.strip.Scale()),int(topBar.height*topBar.strip.Scale()/2));
        // Route the dwell event to our HWND, not the user's desktop cursor (which might be on another monitor).
        SendMessageW(topBar.strip.Handle(),WM_MOUSEMOVE,0,xy);
        SendMessageW(topBar.strip.Handle(),WM_TIMER,kHover,0);
        expect(topBar.preview && topBar.card.Visible() && topBar.opened==weatherIndex,"resting the pointer opens the real forecast HWND without a click");
        SendMessageW(topBar.strip.Handle(),WM_LBUTTONUP,0,xy);expect(!topBar.preview&&topBar.card.Visible(),"a click pins an existing hover preview");
    }else expect(false,"hover fixture present");
}

bool BarWidgets::FinishWidgetReport(std::string& report, std::string& out, bool& passed, auto& expect, auto& bar) {
    bar.kinds = {"media"};
    bar.Place();
    bar.Open(0);
    expect(bar.cardBelow, "a dock moved to the upper edge unfolds down too");
    bar.Hide();
    if (!CheckLower(out)) passed = false;
    if (!CheckPlacement(out)) passed = false;
    if (!reference_local::Check(out))passed=false;
    report = out;
    return passed;
}

void BarWidgets::CheckUpperMedia(auto& expect, RECT& work, auto& sample, auto& pump, RECT& upper, auto& topBar) {
    topBar.probe = true;
    topBar.kinds = {"media"};
    sample.active = sample.canPlay = true;
    sample.title = std::wstring(320, L'W');
    topBar.readMedia = [&]() -> const MediaSession::State& { return sample; };
    topBar.Place();
    expect(topBar.placed.left == upper.left && topBar.pills.size() == 1 && topBar.total <= topBar.height + 112.1f,
           "top bar anchors left and caps long track labels");
    topBar.Open(0);
    pump(420);
    RECT upperCard{};
    GetWindowRect(topBar.card.Handle(), &upperCard);
    expect(topBar.cardBelow && upperCard.top >= upper.bottom && upperCard.bottom <= work.bottom, "top bar unfolds down within the work area");
    SaveProbeWindow(topBar.card.Handle(), DataFolder() + L"\\native-bar-top-media.png");
    topBar.Hide();
}

void BarWidgets::CheckLowerSystem(auto& expect, RECT& laneRect, auto& bar, auto& sample, int& actions) {
    bar.readMedia = [&]() -> const MediaSession::State& { return sample; };
    bar.toggleMedia = [&] { ++actions; sample.playing = !sample.playing; };
    bar.probe = true;
    bar.kinds = {"system", "weather", "battery", "world", "focus", "media"};
    bar.Read();
    bar.Read();
    bar.Place();
    expect(bar.strip.Visible() && bar.pills.size() == 6, "all six pills fit a wide lane");
    expect(bar.placed.right == laneRect.right, "the dock's pills end at the lane's right");
}

void BarWidgets::CheckSystemCard(auto& expect, auto& topBar) {
    topBar.kinds={"system","weather","world","focus","storage","uptime","media","battery"};
    topBar.Place();
    expect(topBar.PillText("system").find(L"CPU ") == 0 &&
           topBar.PillText("system").find(L"RAM ") != std::wstring::npos &&
           topBar.memoryTotalGb > 0, "the compact System face labels real CPU and RAM on a single widget");
}

void BarWidgets::CheckWeatherPills(auto& expect, auto& pump, auto& topBar, auto& captured, const RECT& region) {
    auto wx=std::find_if(topBar.pills.begin(),topBar.pills.end(),[](const Pill& pill){return pill.kind=="weather";});
    CheckRestingStrip(expect, topBar, wx);
    for(int i=0;i<8;i++){pump(160);topBar.Read();}
    const auto settleUpper = [&] {
        const auto deadline = GetTickCount64() + 4000;
        while ((topBar.studioSpring.moving || topBar.arrive.Moving()) && GetTickCount64() < deadline) pump(16);
        return !topBar.studioSpring.moving && !topBar.arrive.Moving();
    };
    auto choose=[&](std::string kind){auto it=std::find_if(topBar.pills.begin(),topBar.pills.end(),[&](const Pill& pill){return pill.kind==kind;});
        if(it==topBar.pills.end())return false;
        topBar.Open(size_t(it-topBar.pills.begin()));
        return settleUpper() && topBar.studioCard && topBar.card.Visible();};
    expect(choose("weather")&&captured(L"weather"),"three-day forecast is captured from the actual expanded window");
    expect(topBar.studioAnchor.top==topBar.studioBox.top && EqualRect(&region,&topBar.compactPlaced),"forecast grows from its source without changing the saved compact lane");
    expect(topBar.WithinStudio({topBar.studioAnchor.left+2,topBar.studioAnchor.bottom+1}),"moving from glyph into forecast preserves the pointer bridge");
    expect(choose("world")&&captured(L"world"),"timezone card renders an analog and digital reading");
    CheckWorldLayout(expect, topBar, captured);
    // Deliberately disagree with the panel theme: the compact and expanded faces
    // must both use the dock color, not a panel that happens to look close in dark mode.
    topBar.Fold();
    expect(settleUpper(), "upper widget finishes folding before palette change");
    const auto savedLook = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    auto solidLook = savedLook;
    solidLook.Set("DockBackgroundKind", Json::Of(1.0));
    solidLook.Set("DockBackgroundColor", Json::Of(std::wstring(L"#B4C7D9")));
    dock_look::Reload(solidLook);
    CheckWorldColor(expect, topBar, settleUpper, choose);
    dock_look::Reload(savedLook);
    CheckSystemCard(expect, topBar);
    expect(choose("system")&&captured(L"system"),"the expanded System face includes CPU history and physical memory");
    expect(choose("focus"),"focus uses a dedicated session controller");
    topBar.StudioPress(131,112);expect(topBar.focusMinutes==50,"50-minute preset is selectable without starting a timer");
    topBar.RenderCard();pump(100);expect(captured(L"focus"),"focus controls capture from the real card");
    topBar.preview=true;topBar.TrackStudio({topBar.studioBox.left+45,topBar.studioBox.top+81},100);expect(!topBar.awaySince,"hovering within the expanded card never starts dismissal");
    POINT outside{topBar.studioBox.right+50,topBar.studioBox.bottom+50};topBar.TrackStudio(outside,100);topBar.TrackStudio(outside,500);
    expect(settleUpper() && !topBar.card.Visible(),"a hover preview closes after the pointer leaves both surfaces");
}

void BarWidgets::CheckSystemPills(auto& expect, RECT& work, RECT& upper, auto& topBar) {
    topBar.kinds={"system","storage","media","focus","world","uptime"};upper.right=upper.left+180;
    topBar.Place();const auto firstPage=topBar.pills.front().kind;
    if (topBar.pills.size() >= 2 && dock_look::AdaptiveInkEnabled()) {
        CheckNeighborMotion(expect, topBar);
    }
    expect(topBar.overflow>0 && topBar.pills.back().kind=="more","narrow companion lane exposes hidden widgets through +N");
    topBar.ChangePage(1);expect(topBar.pills.front().kind!=firstPage,"paging reaches another configured widget without enlarging the bar");
    // Exercise the current top strip using its own window only. No OS input injection or live accounts.
    upper.right=work.right-30;topBar.kinds={"system","weather","world","focus","storage","uptime","media","battery"};
}

void BarWidgets::CheckForecast(auto& expect, WeatherReport& forecast) {
    SYSTEMTIME today{};
    GetLocalTime(&today);
    const std::string forecastJson=R"({"current":{"temperature_2m":11,"weather_code":0,"is_day":1},"daily":{"time":["2026-12-09","2026-12-10","2026-12-11"],"temperature_2m_min":[3,5,4],"temperature_2m_max":[12,10,9],"precipitation_probability_max":[10,null,65]}})";
    expect(Weather::Parse(forecastJson,today,forecast)&&forecast.days.size()==3 && forecast.days[1].rain==-1 && !forecast.rainKnown,"optional daily data is real and missing probabilities stay unknown");
    WeatherReport malformed;expect(Weather::Parse(R"({"current":{"temperature_2m":2},"daily":{"time":["2026-12-09"],"temperature_2m_min":[11],"temperature_2m_max":[2]}})",today,malformed)&&malformed.days.empty(),"invalid ranges are not shown");
}

void BarWidgets::CheckUpperWidgetStudio(auto& expect, auto& work, auto& pump, auto& upper, auto& topBar) {
    const bool wasCompanion=style::companionBar;style::companionBar=true;
    CheckSystemPills(expect, work, upper, topBar);
    auto captured=[&](const std::wstring& file){
        RECT bounds{};if(!topBar.card.VisibleFootprint(bounds))return false;
        MapWindowPoints(nullptr,topBar.card.Handle(),reinterpret_cast<POINT*>(&bounds),2);
        return companion_capture::Save(topBar.card.Handle(),bounds,DataFolder()+L"\\studio-"+file+L".png");
    };
    WeatherReport forecast;
    CheckForecast(expect, forecast);
    topBar.probeWeather = &forecast;
    topBar.Read();
    topBar.Place();
    const auto region=topBar.compactPlaced;
    CheckWeatherPills(expect, pump, topBar, captured, region);
    CheckFocusCard(expect, topBar);
    style::companionBar=wasCompanion;topBar.Hide();
}

bool BarWidgets::Check(std::string& report) {
    std::string out;
    bool ok = true;
    auto expect = [&](bool value, const char* what) {
        out += std::string(value ? "PASS " : "FAIL ") + what + "\n";
        ok = ok && value;
    };
    if(GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0) && !reference_local::CheckImages(out))ok=false;
    CheckWidgetKinds(expect);
    // Pictures: a strip of every kind in a lane of its own, then each card.
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT laneRect{work.left + 200, work.bottom - 120, work.right - 200, work.bottom - 76};
    BarWidgets bar(false, [&](RECT& lane) {
        lane = laneRect;
        return true;
    });
    MediaSession::State sample = MediaCard::Sample();
    sample.active = sample.playing = sample.canPlay = true;
    sample.title = L"City Lights";
    sample.artist = L"Test artist";
    int actions = 0;
    CheckLowerSystem(expect, laneRect, bar, sample, actions);
    auto pump = [](DWORD ms) {
        PumpWidgetFrames(ms);
    };
    pump(400);
    SaveProbeWindow(bar.strip.Handle(), DataFolder() + L"\\native-bar-strip.png");
    CheckSystemStrip(expect, work, laneRect, bar, sample, actions, pump);
    RECT upper{work.left + 30, work.top + 4, work.right - 30, work.top + 44};
    BarWidgets topBar(true, [&](RECT& lane) { lane = upper; return true; });
    CheckUpperMedia(expect, work, sample, pump, upper, topBar);
    CheckUpperWidgetStudio(expect, work, pump, upper, topBar);
    laneRect = upper;
    return FinishWidgetReport(report, out, ok, expect, bar);
}

}  // namespace otb
