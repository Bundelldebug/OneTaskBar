#include "dock/BarWidgets.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

#include "activity/OrielActivities.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "PanelProbe.h"
#include "shell/Pins.h"
#include "system/Weather.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "dock/Dock.h"
#include "ui/DockLook.h"
#include "ui/Material.h"
#include "ui/MediaCard.h"
#include "ui/Style.h"

namespace otb {

namespace {

constexpr UINT_PTR kRead = 1, kOutside = 2, kInk = 3, kHover = 4;
constexpr UINT kWeatherMessage = WM_APP + 41, kInkMessage = WM_APP + 42;
constexpr float kGap = 0, kCardWidth = 252, kCardHeight = 138, kCardRadius = 22;

D2D1_COLOR_F Rgb(UINT rgb, float alpha = 1) { return D2D1::ColorF(rgb, alpha); }
D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(1, 1, 1, alpha); }

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

ULONGLONG Ticks(const FILETIME& t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

std::vector<std::string> SplitKinds(const std::wstring& text) {
    std::vector<std::string> out;
    std::string word;
    auto flush = [&] {
        if (!word.empty() && (word == "system" || word == "weather" || word == "battery" || word == "world" || word == "focus" || word == "media" || word == "storage" || word == "uptime") &&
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
    static const wchar_t* const zones[][2] = {{L"GMT Standard Time", L"런던"}, {L"Eastern Standard Time", L"뉴욕"}, {L"Pacific Standard Time", L"LA"},
                                              {L"Romance Standard Time", L"파리"}, {L"Tokyo Standard Time", L"도쿄"}, {L"China Standard Time", L"베이징"},
                                              {L"AUS Eastern Standard Time", L"시드니"}, {L"UTC", L"UTC"}, {L"Korea Standard Time", L"서울"}};
    for (const auto& zone : zones)
        if (id == zone[0]) return loc::T(zone[1]);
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
        context->CreateSolidColorBrush(day ? Rgb(0xFFC233) : Rgb(0xD8DEF0), brush.Put());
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
        context->CreateSolidColorBrush(Rgb(0x6FB6FF), drop.Put());
        if (drop)
            for (int i = -1; i <= 1; ++i)
                context->DrawLine(D2D1::Point2F(c.x + i * size * .2f, c.y + size * .3f), D2D1::Point2F(c.x + i * size * .2f - size * .06f, c.y + size * .44f), drop.Get(),
                                  size * .07f);
    }
}

}  // namespace

BarWidgets::BarWidgets(bool topBar, std::function<bool(RECT& lane)> laneOf)
    : top(topBar), lane(std::move(laneOf)), strip(L"One TaskBar · 바 위젯", false, true), card(L"One TaskBar · 바 위젯 카드", false, true) {
    strip.SetDockGlass();
    strip.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    card.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return CardMessage(message, w, l, result); });
    Reload();
}

BarWidgets::~BarWidgets() {
    FrameClock::Instance().Stop(this);
    FrameClock::Instance().Stop(&inkDark);
    if (strip.Handle()) {
        KillTimer(strip.Handle(), kRead);
        KillTimer(strip.Handle(), kOutside);
    }
}

void BarWidgets::Reload() {
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    const wchar_t* fallback = top ? L"system,weather,world" : L"system,weather,focus";
    pageOffset = overflow = 0;
    kinds = SplitKinds(settings[top ? "TopBarWidgets" : "BarWidgets"].String(fallback));
    zone = settings["BarWidgetZone"].String(L"UTC");
    zoneLabel = ZoneLabel(zone);
    // Weather is shown only when it is set up; nothing is asked of the internet otherwise.
    if (!Weather::Instance().Configured() && !probe) kinds.erase(std::remove(kinds.begin(), kinds.end(), "weather"), kinds.end());
    SYSTEM_POWER_STATUS power{};
    if (!probe && GetSystemPowerStatus(&power) && (power.BatteryFlag & 128))
        kinds.erase(std::remove(kinds.begin(), kinds.end(), "battery"), kinds.end());
    if(Studio() && std::find(kinds.begin(),kinds.end(),"weather")!=kinds.end())SnapshotForecast();
    Fold();
    Place();
}

D2D1_COLOR_F BarWidgets::Ink(float alpha) const {
    // white (0) to the dock's dark ink (1).
    const float k = std::clamp(inkDark.value, 0.f, 1.f);
    return D2D1::ColorF(1 + (25 / 255.f - 1) * k, 1 + (34 / 255.f - 1) * k, 1 + (30 / 255.f - 1) * k, alpha);
}

void BarWidgets::Animate() {
    if (!FrameClock::Instance().Running(&inkDark)) FrameClock::Instance().Run(&inkDark, [this](double seconds) { return Glide(seconds); });
}

bool BarWidgets::Glide(double seconds) {
    if (!strip.Visible()) return false;
    inkDark.Step(seconds);
    arrive.Step(seconds);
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
    SetTimer(strip.Handle(), kInk, 1000, nullptr);
    if (inkBusy || !strip.Visible() || probe) return;
    if (dock_look::Mode() == dock_look::Solid || dock_look::Mode() == dock_look::Picture) return;
    RECT area = placed;
    inkBusy = true;
    HWND target = strip.Handle();
    std::thread([area, target] {
        auto* value = new double(SampleLuminance(area));
        if (!PostMessageW(target, kInkMessage, 0, reinterpret_cast<LPARAM>(value))) delete value;
    }).detach();
}

void BarWidgets::UseInk(double sampled) {
    inkBusy = false;
    if (sampled < 0) return;
    // As Dock::UseInk: take the glass tint back out, and two thresholds so the words do not flicker.
    double coverage = dock_look::Mode() == dock_look::IconsOnly ? 0 : .3, own = style::DockDark() ? .1 : .9;
    double behind = std::clamp((sampled - coverage * own) / (1 - coverage), 0.0, 1.0);
    bool wasLight = !darkInk;
    bool light = inkKnown ? (wasLight ? behind < .60 : behind < .50) : behind < .55;
    const bool first = !inkKnown;
    inkKnown = true;
    if (light == wasLight && !first) return;
    darkInk = !light;
    if (first) inkDark.value = darkInk ? 1.f : 0.f;
    inkDark.Start(darkInk ? 1.f : 0.f, .28, 1);
    Animate();
}

void BarWidgets::Hide() {
    KillTimer(strip.Handle(), kInk);
    KillTimer(strip.Handle(), kHover);
    hovered=-1;
    Fold();
    if (strip.Visible()) {strip.Hide();lastIdle=lastKernel=lastUser=0;cpuHistory.clear();}
    // While hidden the timer only asks whether the bar is back (no readings); with nothing to show it stops.
    if (kinds.empty()) KillTimer(strip.Handle(), kRead);
    else SetTimer(strip.Handle(), kRead, 2000, nullptr);
}

void BarWidgets::Read() {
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
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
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
    if (GlobalMemoryStatusEx(&state) && state.ullTotalPhys) {
        memory = state.dwMemoryLoad;
        memoryTotalGb = state.ullTotalPhys / 1073741824.0;
        memoryUsedGb = (state.ullTotalPhys - state.ullAvailPhys) / 1073741824.0;
    }
    SYSTEM_POWER_STATUS power{};
    if (GetSystemPowerStatus(&power) && power.BatteryLifePercent <= 100) {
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

const MediaSession::State& BarWidgets::Media() const {
    static const MediaSession::State empty{};
    return readMedia ? readMedia() : empty;
}

void BarWidgets::MediaChanged() {
    if (!strip.Visible() || std::find(kinds.begin(), kinds.end(), "media") == kinds.end()) return;
    Place();
    if (opened >= 0 && opened < int(pills.size()) && pills[opened].kind == "media") RenderCard();
}

std::wstring BarWidgets::PillText(const std::string& kind) const {
    if (kind == "more") return L"+" + std::to_wstring(overflow);
    if (kind == "uptime") {
        const auto minutes=GetTickCount64()/60000;
        return std::to_wstring(minutes/60)+L":"+(minutes%60<10?L"0":L"")+std::to_wstring(minutes%60);
    }
    if (kind == "storage") return diskTotal ? std::to_wstring((diskTotal-diskFree)*100/diskTotal) + L"%" : L"—";
    if (kind == "media") {
        const auto& media = Media();
        return media.active && !media.title.empty() ? media.title : loc::T(L"미디어");
    }
    wchar_t text[64];
    if (kind == "system") {
        if(Studio() && cpuHistory.empty()) return L"—";
        if(Studio()) swprintf(text,64,L"%d%%",int(cpu+.5));
        else swprintf(text, 64, L"%d%%  ·  %d%%", int(cpu + .5), int(memory + .5));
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

const char* BarWidgets::PillGlyph(const std::string& kind) const {
    if (kind == "more") return "chevron";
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
        float width = draw::TextWidth(PillText(kind), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + height + 10;
        if (kind == "media") width = std::min(width, height + 112.f);
        pills.push_back(Pill{kind, total, width});
        total += width + kGap;
    }
    if (!pills.empty()) total -= kGap;
}

void BarWidgets::LowerLaneChanged() {
    RECT available{};
    if (top || !lane || !lane(available)) {
        if (!top) Hide();
        return;
    }
    if (!strip.Visible() || !EqualRect(&available, &lastLowerLane)) Place();
}

void BarWidgets::Place() {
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
    height = std::clamp((free.bottom - free.top) / scale - (top ? 4.f : 0.f), 20.f, 48.f);
    Measure();
    // Drop pills from the far end until they fit the free part.
    const float room = (free.right - free.left) / scale;
    overflow=0;shownOnPage=0;
    if((!top || style::companionBar) && total>room && room>=48 && !pills.empty()){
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
    while (!pills.empty() && total > room+.01f) {
        total -= pills.back().width + (pills.size() > 1 ? kGap : 0);
        pills.pop_back();
    }
    if (pills.empty()) {
        Hide();
        return;
    }
    if (opened >= int(pills.size())) Fold();
    const int w = std::min(int(free.right-free.left), int(std::ceil(total * scale))), h = int(std::ceil(height * scale));
    const int x = top ? free.left : free.right - w;
    const int y = (free.top + free.bottom - h) / 2;
    if (!strip.Visible() || x != placed.left || y != placed.top || w != placed.right - placed.left || h != placed.bottom - placed.top) {
        strip.Place(x, y, w, h);
        placed = RECT{x, y, x + w, y + h};
    }
    if (!top && opened >= 0 && opened < int(pills.size()) && !folding && card.Visible()) PlaceCard(size_t(opened));
    // The companion strip reads as a single menu band, not a row of little floating buttons.
    strip.SetBackdropHidden(Studio());
    // One glass capsule like the dock's status capsule, the widgets side by side inside it.
    const D2D1_RECT_F shape = D2D1::RectF(0, 0, total, height);
    strip.SetGlassShape(shape, height / 2);
    strip.DrawPlate([&](ID2D1DeviceContext* context) { if (!Studio()) material::DockPlate(context, shape, height / 2); });
    Tween off;
    off.from = off.to = off.value = 0;
    hover.resize(pills.size(), off);
    if (!strip.Visible()) {
        // the pale or dark glass's own ink until the backdrop is read.
        if (!inkKnown) inkDark.value = (style::Fluid() ? style::Day() : !style::DockDark()) && dock_look::Mode() != dock_look::IconsOnly ? 1.f : 0.f;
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
    if(studioCard && opened>=0 && size_t(opened)<pills.size() && !folding && card.Visible()){
        const auto& selected=pills[opened];
        RECT anchor={placed.left+LONG(selected.left*scale),placed.top,placed.left+LONG((selected.left+selected.width)*scale),placed.bottom};
        if(!EqualRect(&studioAnchor,&anchor) || studioHeight!=StudioHeight(selected.kind)){
            const bool wasPreview=preview;Open(size_t(opened));preview=wasPreview;
        }
    }
    SetTimer(strip.Handle(), kRead, probe ? 60000 : 2000, nullptr);
}

void BarWidgets::Render() {
    strip.Draw([&](ID2D1DeviceContext* context) {
        for (size_t i = 0; i < pills.size(); ++i) {
            const auto& pill = pills[i];
            const D2D1_RECT_F box = D2D1::RectF(pill.left + 3, 3, pill.left + pill.width - 3, height - 3);
            const float radius = (height - 6) / 2;
            const float lit = int(i) == opened ? 1.f : i < hover.size() ? std::clamp(hover[i].value, 0.f, 1.f) : 0.f;
            if (lit > .01f) Round(context, box, radius, Ink((int(i) == opened ? .16f : .1f) * lit));
            if (i > 0 && !Studio()) Round(context, D2D1::RectF(pill.left - .5f, height * .3f, pill.left + .5f, height * .7f), 0, Ink(.18f));
            activity::Item focus;
            if (!Studio() && pill.kind == "focus" && Focus(focus) && focus.total > 0) {
                // What has passed of the session, a thin line under the words.
                const float from = box.left + height * .5f, to = box.right - height * .3f;
                const double done = std::clamp(1 - focus.seconds / focus.total, 0.0, 1.0);
                Round(context, D2D1::RectF(from, height - 7.5f, to, height - 5.5f), 1, Ink(.18f));
                Round(context, D2D1::RectF(from, height - 7.5f, from + float((to - from) * done), height - 5.5f), 1, Ink(.85f));
            }
            const D2D1_POINT_2F mark = D2D1::Point2F(pill.left + height / 2 + 1, height / 2);
            if (const char* glyph = PillGlyph(pill.kind)) glyphs::Draw(context, glyph, Ink(.92f), mark, std::min(height * .48f, 18.f));
            else {
                WeatherReport report;
                bool known = ReadForecast(report);
                if(known) WeatherMark(context,report.code,report.day,mark,std::min(height*.58f,22.f));
                else draw::Label(context,L"·",12,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Center,D2D1::RectF(mark.x-6,0,mark.x+6,height),Ink(.65f),false);
            }
            draw::Label(context, PillText(pill.kind), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                        D2D1::RectF(pill.left + height + 1, 0, pill.left + pill.width - 6, height), Ink(.95f), false);
        }
    });
}

bool BarWidgets::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    switch (message) {
    case WM_TIMER:
        if(w==kHover){
            KillTimer(strip.Handle(),kHover);
            if(Studio() && hovered>=0 && size_t(hovered)<pills.size() && pills[hovered].kind!="more" &&
                    (opened<0 || preview || folding)){
                Open(size_t(hovered));preview=true;
            }
            return true;
        }
        if (w == kRead) {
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
        if (w == kInk) {
            SampleInk();
            return true;
        }
        if (w == kOutside) {
            // A press anywhere but on the strip or the card folds the card.
            const bool down = GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0;
            if(preview && studioCard){POINT p{};GetCursorPos(&p);TrackStudio(p,GetTickCount64());}
            if (GetAsyncKeyState(VK_ESCAPE) < 0) Fold();
            else if (down) {
                POINT at;
                GetCursorPos(&at);
                HWND under = WindowFromPoint(at);
                if (under != strip.Handle() && under != card.Handle()) Fold();
            }
            return true;
        }
        return false;
    case kInkMessage: {
        auto* value = reinterpret_cast<double*>(l);
        UseInk(value ? *value : -1);
        delete value;
        return true;
    }
    case kWeatherMessage:
        if(Studio())SnapshotForecast();
        Measure();
        Place();
        return true;
    case WM_MOUSEMOVE: {
        const float x = GET_X_LPARAM(l) / strip.Scale();
        int now = -1;
        for (size_t i = 0; i < pills.size(); ++i)
            if (x >= pills[i].left && x < pills[i].left + pills[i].width) now = int(i);
        if (now != hovered) {
            if (hovered >= 0 && size_t(hovered) < hover.size()) hover[size_t(hovered)].Start(0, .2, 1);
            if (now >= 0 && size_t(now) < hover.size()) hover[size_t(now)].Start(1, .16, 1);
            Animate();
            hovered = now;
            if(Studio()){KillTimer(strip.Handle(),kHover);if(now>=0 && now!=opened)SetTimer(strip.Handle(),kHover,250,nullptr);}
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, strip.Handle(), 0};
            TrackMouseEvent(&track);
            Render();
        }
        return true;
    }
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
        const float x = GET_X_LPARAM(l) / strip.Scale();
        for (size_t i = 0; i < pills.size(); ++i)
            if (x >= pills[i].left && x < pills[i].left + pills[i].width) {
                KillTimer(strip.Handle(),kHover);
                if (int(i)==opened && preview) { preview=false;awaySince=0; }
                else if (int(i) == opened) Fold();
                else Open(i);
                return true;
            }
        return true;
    }
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        Place();
        return true;
    default:
        return false;
    }
}

void BarWidgets::ChangePage(int direction) {
    if((top && !style::companionBar) || !overflow || !shownOnPage || kinds.empty())return;
    const auto step=std::max<size_t>(1,shownOnPage);
    pageOffset=(pageOffset+(direction>0?step:kinds.size()-step))%kinds.size();
    if(opened>=0){card.Hide();opened=-1;folding=false;FrameClock::Instance().Stop(this);KillTimer(strip.Handle(),kOutside);}
    Place();
    if(style::Animations()){arrive.value=.67f;arrive.Start(1,.2,.86);Animate();}
}
void BarWidgets::Open(size_t index) {
    if (index >= pills.size()) return;
    if(pills[index].kind=="more"){ChangePage(1);return;}
    const bool same = opened==int(index) && card.Visible() && !folding;
    studioCard=Studio();preview=false;awaySince=0;
    opened = int(index);
    folding = false;
    const float scale = strip.Scale();
    studioHeight=StudioHeight(pills[index].kind);
    const int w = int(std::ceil((studioCard?studioWidth:kCardWidth) * scale)), h = int(std::ceil((studioCard?studioHeight:kCardHeight) * scale));
    const int pillCentre = placed.left + int((pills[index].left + pills[index].width / 2) * scale);
    HMONITOR monitor = MonitorFromRect(&placed, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    const RECT bounds = info.rcWork;
    const int gap = int(8 * scale);
    const int below = bounds.bottom - placed.bottom, above = placed.top - bounds.top;
    // A bottom-dock widget can also sit at the top. Pick the side that actually has room.
    cardBelow = below >= h + gap && (top || above < h + gap);
    if (below < h + gap && above < h + gap) cardBelow = below > above;
    const int x = std::clamp(pillCentre - w / 2, int(bounds.left), std::max(int(bounds.left), int(bounds.right) - w));
    // On an appbar monitor the work area excludes the actual bar; the expanded face must start AT its source.
    const int y = studioCard ? std::clamp(int(cardBelow ? placed.top : placed.bottom-h),int(info.rcMonitor.top),std::max(int(info.rcMonitor.top),int(info.rcMonitor.bottom)-h))
        : std::clamp(int(cardBelow ? placed.bottom+gap : placed.top-h-gap),int(bounds.top),std::max(int(bounds.top),int(bounds.bottom)-h));
    studioAnchor={placed.left+LONG(pills[index].left*scale),placed.top,placed.left+LONG((pills[index].left+pills[index].width)*scale),placed.bottom};
    studioBox={x,y,x+w,y+h};
    card.UseMonitorDpi(monitor);
    card.Place(x, y, w, h);
    if (!top) PlaceCard(index);
    // The launcher panels' glass (material::GlassPlate), not a look of its own.
    const D2D1_RECT_F cardShape = D2D1::RectF(0, 0, kCardWidth, kCardHeight);
    card.SetBackdropHidden(studioCard);
    card.SetGlassShape(cardShape, kCardRadius);
    card.DrawPlate([&](ID2D1DeviceContext* context) { if(!studioCard) material::GlassPlate(context, cardShape, kCardRadius); });
    unfold.value = same || !style::Animations()?1.f:0.f;
    unfold.Start(1, studioCard?.23:.32, studioCard?1:.82);
    if(studioCard){card.SetContentMotion(1,1,.5f,.5f,0);StudioMotion(unfold.value);}else card.SetContentClip(nullptr);
    RenderCard();
    card.Show();
    SetTimer(strip.Handle(), kOutside, 80, nullptr);
    Render();
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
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
        Render();
        return;
    }
    folding = true;
    unfold.Start(0, .2, 1);
    FrameClock::Instance().Run(this, [this](double seconds) { return Step(seconds); });
}

bool BarWidgets::Step(double seconds) {
    unfold.Step(seconds);
    const float v = std::clamp(unfold.value, 0.f, 1.f);
    // Grows out of the pill's edge: from the bottom for the dock, from the top for the top bar.
    if(studioCard) {StudioMotion(v);RenderCard();}
    else card.SetContentMotion(v, .86f + .14f * v, .5f, cardBelow ? 0.f : 1.f, (1 - v) * (cardBelow ? -10.f : 10.f));
    if (unfold.Moving()) return true;
    if (folding) {
        folding = false;
        opened = -1;
        card.Hide();
        Render();
    }
    return false;
}

void BarWidgets::RenderCard() {
    if (opened < 0 || opened >= int(pills.size())) return;
    const std::string kind = pills[opened].kind;
    card.Draw([&](ID2D1DeviceContext* context) {
        if(studioCard) {
            StudioContent(context,kind);
            // Carry the actual collapsed glyph/readout through the attachment seam before the full heading takes over.
            const float mix=std::clamp((.60f-unfold.value)/.6f,0.f,1.f);
            if(mix>.005f){
                const float sx=(studioAnchor.left-studioBox.left)/card.Scale(),sy=(studioAnchor.top-studioBox.top)/card.Scale();
                const float chip=(studioAnchor.right-studioAnchor.left)/card.Scale();
                Round(context,D2D1::RectF(0,0,studioWidth,studioHeight),16,D2D1::ColorF(style::Day()?0xF6F7FA:0x191C22,mix));
                const auto fg=D2D1::ColorF(style::Day()?0x1B1E26:0xF5F7FC,mix);
                if(const auto* g=PillGlyph(kind))glyphs::Draw(context,g,fg,D2D1::Point2F(sx+height/2+1,sy+height/2),std::min(height*.48f,18.f));
                draw::Label(context,PillText(kind),12.5f,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,
                      D2D1::RectF(sx+height+1,sy,sx+chip-4,sy+height),fg,false);
            }
            return;
        }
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
            const auto& media = Media();
            label(loc::T(L"미디어"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
            Com<ID2D1Bitmap> cover;
            if (media.active && media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, cover.Put());
            if (cover) draw::Cover(context, cover.Get(), D2D1::RectF(18, 38, 64, 84), 10);
            const float left = cover ? 73.f : 18.f;
            label(!media.active ? loc::T(L"재생 중인 미디어 없음") : media.title.empty() ? loc::T(L"미디어") : media.title,
                  17, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(left, 36, kCardWidth - 18, 65), material::Text());
            if (media.active) {
                label(media.artist, 12, DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(left, 66, kCardWidth - 18, 88), material::Muted());
                if (media.canPlay) label(loc::T(media.playing ? L"일시정지" : L"재생"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, foot, material::Text());
            }
        } else if (kind == "system") {
            label(loc::T(L"시스템"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
            swprintf(text, 96, L"CPU %d%%", int(cpu + .5));
            label(text, 28, DWRITE_FONT_WEIGHT_BOLD, big, White());
            swprintf(text, 96, L"%ls %.1f / %.1f GB (%d%%)", loc::T(L"메모리").c_str(), memoryUsedGb, memoryTotalGb, int(memory + .5));
            label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
            // The last 80 s of CPU use.
            if (cpuHistory.size() > 1) {
                Com<ID2D1SolidColorBrush> brush;
                context->CreateSolidColorBrush(White(.8f), brush.Put());
                const float left = 150, right = kCardWidth - 18, bottom = 70, span = 30;
                for (size_t i = 1; brush && i < cpuHistory.size(); ++i) {
                    float x0 = left + (right - left) * float(i - 1) / 39, x1 = left + (right - left) * float(i) / 39;
                    context->DrawLine(D2D1::Point2F(x0, bottom - span * float(cpuHistory[i - 1] / 100)), D2D1::Point2F(x1, bottom - span * float(cpuHistory[i] / 100)),
                                      brush.Get(), 1.6f);
                }
            }
            label(loc::T(L"작업 관리자 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
        } else if (kind == "weather") {
            WeatherReport report;
            const bool known = Weather::Instance().Current(report);
            std::wstring place = Weather::Instance().PlaceName();
            label(place.empty() ? loc::T(L"날씨") : place, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
            if (known) {
                swprintf(text, 96, L"%d°", int(std::lround(report.temperature)));
                label(text, 32, DWRITE_FONT_WEIGHT_BOLD, big, White());
                WeatherMark(context, report.code, report.day, D2D1::Point2F(kCardWidth - 50, 54), 46);
                swprintf(text, 96, L"%ls · %ls %d%%", report.summary.c_str(), loc::T(L"비").c_str(), report.rainPercent);
                label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
            } else {
                std::wstring problem = Weather::Instance().Problem();
                label(problem.empty() ? loc::T(L"날씨를 읽는 중") : problem, 13, DWRITE_FONT_WEIGHT_NORMAL, big, White(.7f));
            }
            label(loc::T(L"날씨 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
        } else if (kind == "battery") {
            label(loc::T(L"배터리"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
            swprintf(text, 96, L"%d%%", std::max(battery, 0));
            label(text, 30, DWRITE_FONT_WEIGHT_BOLD, big, White());
            // The level as a bar.
            const D2D1_RECT_F track = D2D1::RectF(120, 48, kCardWidth - 18, 60);
            Round(context, track, 6, White(.14f));
            Round(context, D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * std::max(battery, 0) / 100.f, track.bottom), 6,
                  battery >= 0 && battery < 20 && !charging ? Rgb(0xFF5A5A) : White(.9f));
            if (charging) label(loc::T(L"충전 중"), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
            else if (batteryMinutes > 0) {
                swprintf(text, 96, loc::T(L"%d시간 %d분 남음").c_str(), batteryMinutes / 60, batteryMinutes % 60);
                label(text, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
            }
            label(loc::T(L"전원 설정 열기"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
        } else if (kind == "world") {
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
        } else {
            activity::Item item;
            const bool running = Focus(item);
            label(running ? loc::T(item.title) : loc::T(L"집중"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, head, material::Muted());
            label(running ? Minutes(item.seconds) : L"25:00", 32, DWRITE_FONT_WEIGHT_BOLD, big, White());
            if (running && item.total > 0) {
                const D2D1_RECT_F track = D2D1::RectF(18, 82, kCardWidth - 18, 88);
                Round(context, track, 3, White(.14f));
                Round(context, D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * float(1 - item.seconds / item.total), track.bottom), 3,
                      White(.9f));
            } else {
                label(loc::T(L"25분 동안 한 가지에만"), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, line, White(.75f));
            }
            label(running ? loc::T(L"눌러서 끝내기") : loc::T(L"눌러서 시작"), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, foot, White(.5f));
        }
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
    RECT a=studioAnchor,b=studioBox;InflateRect(&a,3,3);InflateRect(&b,3,3);
    return PtInRect(&a,p)||PtInRect(&b,p);
}
void BarWidgets::TrackStudio(POINT p,ULONGLONG now){
    if(!preview || folding)return;
    if(WithinStudio(p)){awaySince=0;return;}
    if(!awaySince)awaySince=now;else if(now-awaySince>240)Fold();
}
float BarWidgets::StudioHeight(const std::string& kind) const {
    if(kind=="system")return 192;
    if(kind=="weather"){WeatherReport r;if(ReadForecast(r))return 114.f+27*r.days.size()+20;return 102;}
    if(kind=="focus")return 178;
    if(kind=="world")return 134;
    if(kind=="media")return 126;
    return 144;
}
void BarWidgets::StudioMotion(float v){
    if(v>=.999f){card.SetContentClip(nullptr);return;}
    const auto s=card.Scale();
    const auto mix=[&](float from,float to){return from+(to-from)*v;};
    const float l=mix((studioAnchor.left-studioBox.left)/s,0),r=mix((studioAnchor.right-studioBox.left)/s,studioWidth);
    const float t=mix((studioAnchor.top-studioBox.top)/s,0),b=mix((studioAnchor.bottom-studioBox.top)/s,studioHeight);
    Com<ID2D1RoundedRectangleGeometry> outline;
    const float radius=std::min(16.f,std::max(2.f,(b-t)/2));
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(D2D1::RectF(l,t,r,b),radius,radius),outline.Put());
    if(outline)card.SetContentClip(outline.Get());
}

bool BarWidgets::CardMessage(UINT message, WPARAM, LPARAM l, LRESULT&) {
    if(studioCard && message==WM_MOUSEMOVE){awaySince=0;return true;}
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
    else if (kind == "world") {
        if (openCalendar) openCalendar();
    } else {
        activity::Item item;
        if (Focus(item)) activity::oriel::StopCountdown();
        else activity::oriel::StartCountdown(25 * 60, true);
        Measure();
        Place();
    }
}

bool BarWidgets::Check(std::string& report) {
    std::string out;
    bool ok = true;
    auto expect = [&](bool value, const char* what) {
        out += std::string(value ? "PASS " : "FAIL ") + what + "\n";
        ok = ok && value;
    };
    auto kinds = SplitKinds(L"System, weather;; nonsense,focus,system ,world,battery");
    expect(kinds.size() == 5 && kinds[0] == "system" && kinds[4] == "battery", "the list keeps known kinds once, in order");
    expect(SplitKinds(L"uptime,storage,storage").size()==2, "uptime and system storage can be pinned independently");
    expect(SplitKinds(L"media,media;MEDIA").size() == 1, "opt-in media is recognized and deduplicated");
    expect(SplitKinds(L"").empty(), "an empty list shows nothing");
    SYSTEMTIME there;
    double hours = 0;
    expect(TimeIn(L"UTC", there, hours), "UTC is found");
    expect(!TimeIn(L"No Such Zone", there, hours), "an unknown zone is refused");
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
    bar.readMedia = [&]() -> const MediaSession::State& { return sample; };
    bar.toggleMedia = [&] { ++actions; sample.playing = !sample.playing; };
    bar.probe = true;
    bar.kinds = {"system", "weather", "battery", "world", "focus", "media"};
    bar.Read();
    bar.Read();
    bar.Place();
    expect(bar.strip.Visible() && bar.pills.size() == 6, "all six pills fit a wide lane");
    expect(bar.placed.right == laneRect.right, "the dock's pills end at the lane's right");
    auto pump = [](DWORD ms) {
        ULONGLONG until = GetTickCount64() + ms;
        MSG msg;
        while (GetTickCount64() < until) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (FrameClock::Instance().Active()) FrameClock::Instance().Tick();
            Sleep(10);
        }
    };
    pump(400);
    SaveProbeWindow(bar.strip.Handle(), DataFolder() + L"\\native-bar-strip.png");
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
    RECT upper{work.left + 30, work.top + 4, work.right - 30, work.top + 44};
    BarWidgets topBar(true, [&](RECT& lane) { lane = upper; return true; });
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
    const bool wasCompanion=style::companionBar;style::companionBar=true;
    topBar.kinds={"system","storage","media","focus","world","uptime"};upper.right=upper.left+180;
    topBar.Place();const auto firstPage=topBar.pills.front().kind;
    expect(topBar.overflow>0 && topBar.pills.back().kind=="more","narrow companion lane exposes hidden widgets through +N");
    topBar.ChangePage(1);expect(topBar.pills.front().kind!=firstPage,"paging reaches another configured widget without enlarging the bar");
    // Exercise the current top strip using its own window only. No OS input injection or live accounts.
    upper.right=work.right-30;topBar.kinds={"system","weather","world","focus","storage","uptime","media","battery"};
    auto captured=[&](const std::wstring& file){return SaveProbeWindow(topBar.card.Handle(),DataFolder()+L"\\studio-"+file+L".png");};
    WeatherReport forecast;SYSTEMTIME today{};GetLocalTime(&today);
    const std::string wf=R"({"current":{"temperature_2m":11,"weather_code":0,"is_day":1},"daily":{"time":["2026-12-09","2026-12-10","2026-12-11"],"temperature_2m_min":[3,5,4],"temperature_2m_max":[12,10,9],"precipitation_probability_max":[10,null,65]}})";
    expect(Weather::Parse(wf,today,forecast)&&forecast.days.size()==3 && forecast.days[1].rain==-1 && !forecast.rainKnown,"optional daily data is real and missing probabilities stay unknown");
    WeatherReport malformed;expect(Weather::Parse(R"({"current":{"temperature_2m":2},"daily":{"time":["2026-12-09"],"temperature_2m_min":[11],"temperature_2m_max":[2]}})",today,malformed)&&malformed.days.empty(),"invalid ranges are not shown");
    topBar.probeWeather=&forecast;topBar.Read();topBar.Place();
    const auto region=topBar.placed;
    auto wx=std::find_if(topBar.pills.begin(),topBar.pills.end(),[](const Pill& pill){return pill.kind=="weather";});
    if(wx!=topBar.pills.end()){
        const int weatherIndex=int(wx-topBar.pills.begin());
        const LPARAM xy=MAKELPARAM(int((wx->left+wx->width/2)*topBar.strip.Scale()),int(topBar.height*topBar.strip.Scale()/2));
        // Route the dwell event to our HWND, not the user's desktop cursor (which might be on another monitor).
        SendMessageW(topBar.strip.Handle(),WM_MOUSEMOVE,0,xy);
        SendMessageW(topBar.strip.Handle(),WM_TIMER,kHover,0);
        expect(topBar.preview && topBar.card.Visible() && topBar.opened==weatherIndex,"resting the pointer opens the real forecast HWND without a click");
        SendMessageW(topBar.strip.Handle(),WM_LBUTTONUP,0,xy);expect(!topBar.preview&&topBar.card.Visible(),"a click pins an existing hover preview");
    }else expect(false,"hover fixture present");
    for(int i=0;i<8;i++){pump(160);topBar.Read();}
    auto choose=[&](std::string kind){auto it=std::find_if(topBar.pills.begin(),topBar.pills.end(),[&](const Pill& pill){return pill.kind==kind;});
        if(it==topBar.pills.end())return false;
        topBar.Open(size_t(it-topBar.pills.begin()));pump(320);return topBar.studioCard && topBar.card.Visible();};
    expect(choose("weather")&&captured(L"weather"),"three-day forecast is captured from the actual expanded window");
    expect(topBar.studioAnchor.top==topBar.studioBox.top && EqualRect(&region,&topBar.placed),"upper lane stays still; forecast grows out of its source");
    expect(topBar.WithinStudio({topBar.studioAnchor.left+2,topBar.studioAnchor.bottom+1}),"moving from glyph into forecast preserves the pointer bridge");
    expect(choose("world")&&captured(L"world"),"timezone card renders an analog and digital reading");
    expect(choose("system")&&captured(L"system"),"sampled CPU and physical memory share one surface");
    expect(choose("focus"),"focus uses a dedicated session controller");
    topBar.StudioPress(131,112);expect(topBar.focusMinutes==50,"50-minute preset is selectable without starting a timer");
    topBar.RenderCard();pump(100);expect(captured(L"focus"),"focus controls capture from the real card");
    topBar.preview=true;topBar.TrackStudio({topBar.studioBox.left+45,topBar.studioBox.top+81},100);expect(!topBar.awaySince,"hovering within the expanded card never starts dismissal");
    POINT outside{topBar.studioBox.right+50,topBar.studioBox.bottom+50};topBar.TrackStudio(outside,100);topBar.TrackStudio(outside,500);pump(390);
    expect(!topBar.card.Visible(),"a hover preview closes after the pointer leaves both surfaces");
    topBar.probeWeather=nullptr;style::companionBar=wasCompanion;topBar.Hide();
    laneRect = upper;
    bar.kinds = {"media"};
    bar.Place();
    bar.Open(0);
    expect(bar.cardBelow, "a dock moved to the upper edge unfolds down too");
    bar.Hide();
    if (!CheckLower(out)) ok = false;
    report = out;
    return ok;
}

}  // namespace otb
