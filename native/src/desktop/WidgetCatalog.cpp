#include "desktop/WidgetCatalog.h"

#include <windows.h>
#include <shlobj.h>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "ui/Draw.h"
#include "ui/Loc.h"
#include "ui/MediaCard.h"

namespace otb::widgets {

const std::vector<const wchar_t*>& Categories() {
    static const std::vector<const wchar_t*> list = {L"시계·날짜", L"날씨", L"일정", L"미디어·사진", L"기기·시스템", L"바로가기"};
    return list;
}

const std::vector<Kind>& Kinds() {
    static const std::vector<Kind> list = {
        {L"clock-digital", L"디지털 시계", 0, {L"4x2", L"2x2", L"4x1", L"2x1", L"1x1"}, 0x5B63E0, 0x8A4FD0},
        {L"clock-analog", L"아날로그 시계", 0, {L"2x2", L"2x1", L"1x1"}, 0x46587E, 0x242C44},
        {L"clock-dual", L"듀얼 시계", 0, {L"4x2", L"2x2", L"4x1", L"2x1"}, 0x4C62C4, 0x2B3480},
        {L"date", L"오늘 날짜", 0, {L"2x2", L"2x1", L"1x1"}, 0xF0576A, 0xC4385F},
        {L"progress", L"올해 진행률", 0, {L"4x2", L"2x2", L"2x1"}, 0x2FA98E, 0x1C7384},
        {L"weather", L"날씨", 1, {L"2x2", L"2x1", L"1x1"}, 0x3590E8, 0x5AB6EE},
        {L"rain", L"강수 확률", 1, {L"1x1"}, 0x3A70C6, 0x2C93B8},
        {L"moon", L"달의 위상", 1, {L"1x1"}, 0x2A3157, 0x453978},
        {L"calendar", L"달력", 2, {L"2x2", L"4x4"}, 0xE45E78, 0xA84684},
        {L"briefing", L"데일리 브리핑", 2, {L"4x2"}, 0, 0},
        {L"todo", L"리마인더", 2, {L"2x2", L"4x2", L"2x1"}, 0xE99A34, 0xD2682E},
        {L"player", L"플레이어", 3, {L"4x1", L"2x2"}, 0xC24CA4, 0x6948C4},
        {L"photo", L"사진", 3, {L"2x2", L"4x2", L"4x4"}, 0x4A5870, 0x2C3448},
        {L"system", L"시스템 성능", 4, {L"2x2", L"4x2", L"2x1"}, 0x1D8597, 0x32499A},
        {L"ai-usage", L"AI 사용량", 4, {L"2x2", L"4x2", L"2x1"}, 0x4F46E5, 0x0EA5E9},
        {L"network", L"네트워크", 4, {L"2x2", L"2x1"}, 0x2F74EA, 0x4A46C2},
        {L"storage", L"드라이브 저장공간", 4, {L"2x2", L"4x2"}, 0xC4703C, 0x96486C},
        {L"power-list", L"배터리 상태(목록형)", 4, {L"2x2", L"4x2"}, 0x27A862, 0x157F78},
        {L"gauges", L"배터리 상태(원형)", 4, {L"2x1", L"2x2", L"4x1"}, 0x2BA878, 0x1F7396},
        {L"care", L"디바이스 케어", 4, {L"2x2", L"4x1", L"4x2", L"2x1"}, 0x2795BE, 0x2D68B8},
        {L"apps", L"즐겨찾는 앱", 5, {L"4x1", L"2x2", L"4x2"}, 0x5C6880, 0x384056},
        {L"search", L"검색", 5, {L"4x1", L"2x1"}, 0x826EE0, 0x5C86E2}};
    return list;
}

const Kind* Find(const std::wstring& key) {
    for (const auto& kind : Kinds())
        if (key == kind.key) return &kind;
    return nullptr;
}

const std::vector<Colour>& Colours() {
    static const std::vector<Colour> list = {{L"blue", L"파랑", 0x347AF2, 0x3D4EC4},     {L"violet", L"보라", 0x8A5CE6, 0x5538B4},
                                             {L"pink", L"분홍", 0xEC6AA8, 0xB43F94},     {L"red", L"빨강", 0xEA5455, 0xB02F52},
                                             {L"orange", L"주황", 0xF08A3C, 0xCE5430},   {L"amber", L"노랑", 0xE6A92C, 0xC87822},
                                             {L"green", L"초록", 0x35AE62, 0x1A7C66},    {L"teal", L"청록", 0x1FA5A8, 0x1C688E},
                                             {L"graphite", L"먹색", 0x4A5060, 0x252A36}, {L"glass", L"투명 글래스", 0, 0}};
    return list;
}

const Colour* FindColour(const std::wstring& name) {
    for (const auto& colour : Colours())
        if (name == colour.name) return &colour;
    return nullptr;
}

D2D1_COLOR_F Rgb(unsigned value, float alpha) {
    return D2D1::ColorF(((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f, alpha);
}

namespace {

bool Installed(const std::wstring& appId) {
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName((L"shell:AppsFolder\\" + appId).c_str(), nullptr, &item, 0, nullptr)) || !item) return false;
    CoTaskMemFree(item);
    return true;
}

// The forecast in the interface's language.
std::wstring WeatherPage() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = L"";
    if (ResolveLocaleName(loc::Say(L"ko-KR", L"en-US", L"ja-JP", L"zh-CN"), name, ARRAYSIZE(name)) == 0) return L"https://www.msn.com/weather/forecast";
    std::wstring tag(name);
    for (auto& c : tag) c = wchar_t(towlower(c));
    return L"https://www.msn.com/" + tag + L"/weather/forecast";
}

// The first installed app of `apps`, else the fallback address.
std::wstring FirstOf(std::initializer_list<const wchar_t*> apps, const std::wstring& fallback) {
    for (const wchar_t* app : apps)
        if (Installed(app)) return std::wstring(L"app:") + app;
    return fallback;
}

}  // namespace

std::wstring DefaultTarget(const std::wstring& family) {
    if (family.rfind(L"clock-", 0) == 0) return FirstOf({L"Microsoft.WindowsAlarms_8wekyb3d8bbwe!App"}, L"ms-settings:dateandtime");
    if (family == L"briefing" || family == L"calendar" || family == L"date" || family == L"progress")
        return FirstOf({L"microsoft.windowscommunicationsapps_8wekyb3d8bbwe!microsoft.windowslive.calendar",
                        L"Microsoft.OutlookForWindows_8wekyb3d8bbwe!Microsoft.OutlookforWindows"},
                       L"ms-settings:dateandtime");
    if (family == L"weather" || family == L"rain" || family == L"moon")
        return FirstOf({L"Microsoft.BingWeather_8wekyb3d8bbwe!App"}, WeatherPage());
    if (family == L"todo") return FirstOf({L"Microsoft.Todos_8wekyb3d8bbwe!App"}, L"");
    if (family == L"player") return FirstOf({L"Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic"}, L"ms-settings:apps-volume");
    if (family == L"photo") return FirstOf({L"Microsoft.Windows.Photos_8wekyb3d8bbwe!App"}, L"");
    if (family == L"power-list" || family == L"gauges") return L"ms-settings:powersleep";
    if (family == L"care" || family == L"storage") return L"ms-settings:storagesense";
    if (family == L"system") return L"exe:taskmgr.exe";
    if (family == L"network") return L"ms-settings:network-status";
    return L"";
}

std::wstring Target(const std::wstring& family, const std::wstring& open) {
    if (open.empty()) return DefaultTarget(family);
    return open == L"none" ? std::wstring() : open;
}

bool Launch(const std::wstring& target) {
    if (target.empty()) return false;
    if (target.rfind(L"app:", 0) == 0) MediaCard::OpenApp(target.substr(4));  // its window forward, else started
    else if (target.rfind(L"exe:", 0) == 0) shell::Open(target.substr(4));
    else shell::Open(target);
    Log("widgets", "opened");
    return true;
}

std::wstring TargetName(const std::wstring& target) {
    if (target.empty()) return loc::T(L"열지 않음");
    if (target.rfind(L"app:", 0) == 0) {
        std::wstring id = target.substr(4);
        Json file = Json::ReadFile(LegacyDataFolder() + L"\\apps.json");
        for (const auto& app : file.Items())
            if (app["AppID"].String() == id) return app["Name"].String();
        return id.substr(0, id.find(L'_'));
    }
    if (target.rfind(L"ms-settings:", 0) == 0) return loc::T(L"Windows 설정");
    if (target == L"exe:taskmgr.exe") return loc::T(L"작업 관리자");
    if (target.rfind(L"http", 0) == 0) return loc::T(L"웹 페이지");
    size_t slash = target.find_last_of(L"\\/");
    return slash == std::wstring::npos ? target : target.substr(slash + 1);
}

}  // namespace otb::widgets
