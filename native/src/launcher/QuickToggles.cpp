#include "launcher/QuickToggles.h"
#include "shell/SamsungSelect.h"

#include "shell/LogonTask.h"

#include <windows.h>

#include <algorithm>
#include <map>

#include "core/Json.h"
#include "core/RustFeatures.h"
#include "search/SearchData.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"

namespace otb {

namespace {

using toggles::Spec;

// QuickActionCatalog.BaseSpecs, then QuickSettingCatalog.All with the PreferenceData defaults.
const Spec kSpecs[] = {
    {L"mute", "volume", L"음소거", nullptr, false},
    {L"theme", "moon", L"다크 모드", nullptr, false},
    {L"dnd", "dnd", L"방해 금지", nullptr, false},
    {L"efficiency", "leaf", L"전력 절약", nullptr, false},
    {L"awake", "window", L"화면 유지", nullptr, false},
    {L"wifi", "wifi", L"Wi-Fi", nullptr, false},
    {L"bluetooth", "bluetooth", L"블루투스", nullptr, false},
    {L"animations", "play", L"독 애니메이션", "Animations", true},
    {L"startup", "startup", L"자동 실행", nullptr, false},
    {L"slider-scroll", "scroll", L"스크롤 조절", "QuickSliderScroll", false},
    {L"buds", "headphones", L"Galaxy Buds", nullptr, false},
    {L"devices", "devices", L"주변 기기 연결", nullptr, false},
    {L"windows", "windows-settings", L"Windows 설정", nullptr, false},
    {L"capture", "screenshot", L"화면 캡처", nullptr, false},
    {L"manager", "task-manager", L"작업 관리자", nullptr, false},
    {L"ai-select", "smart-select", L"AI 셀렉트", nullptr, false},
    {L"quick-share", "quick-share", L"퀵 쉐어", nullptr, false},
    {L"bixby", "microphone", L"빅스비", nullptr, false},
    {L"second-screen", "second-screen", L"세컨드 스크린", nullptr, false},
    {L"storage-share", "storage-share", L"저장공간 공유", nullptr, false},
    {L"camera-share", "camera-share", L"카메라 공유", nullptr, false},
    {L"night-light", "night-light", L"야간 모드", nullptr, false},
    {L"media-screen", "play", L"전체화면 미디어", nullptr, false},
    {L"timer", "timer", L"타이머", nullptr, false},
    {L"stopwatch", "stopwatch", L"스톱워치", nullptr, false},
    {L"blur", "pref-blur", L"동적 블러", "Blur", true},
    {L"charge-motion", "pref-charge-motion", L"충전 애니메이션", "ChargeAnimation", true},
    {L"hover", "pref-hover", L"호버 확대", "Hover", true},
    {L"running-dots", "pref-running-dots", L"실행 앱 표시", "RunningDots", true},
    {L"seconds", "pref-seconds", L"시계 초 표시", "Seconds", true},
    {L"notification-popups", "pref-notification-popups", L"알림 팝업", "NotificationPopups", true},
    {L"buds-popup", "pref-buds-popup", L"버즈 연결 팝업", "BudsConnectionPopups", true},
    {L"dock-theme", "pref-dock-theme", L"독 색 모드 분리", "SeparateDockTheme", false},
    {L"solid-dock", "pref-solid-dock", L"독 단색 배경", "DockSolidBackground", false},
    {L"duo", "pref-duo", L"듀오 상태 아이콘", "DuoStatusIcon", false},
    {L"numbers", "pref-numbers", L"밝기·음량 수치", "SliderValueNumbers", false},
    {L"window-drop", "pref-window-drop", L"드래그 분할·팝업", "DockWindowDrop", true},
    {L"show-clicks", "pref-hover", L"클릭 표시", "ShowClicks", false},
    {L"microphone", "microphone", L"마이크 끄기", nullptr, false},
    {L"show-keys", "pref-numbers", L"단축키 표시", "ShowKeys", false},
    {L"window-edge", "window", L"창 테두리 표시", "ActiveWindowEdge", false},
    {L"darker", "moon", L"화면 더 어둡게", "ScreenDarker", false},
    {L"dim-others", "moon", L"뒤 창 어둡게", "DimOthers", false},
    {L"cover", "pref-cover", L"큰 미디어 커버", "NowBarLargeCover", false},
    {L"charge-sound", "pref-charge-sound", L"충전 연결음", "ChargeSoundEnabled", false},
    {L"emergency-exit", "pref-emergency-exit", L"긴급 종료 단축키", "EmergencyExit", true},
    {L"native-start", "pref-native-start", L"Windows 시작 키", "NativeStartKey", true},
    {L"native-search", "pref-native-search", L"Windows 검색", "NativeSearch", false},
    {L"native-switcher", "pref-native-switcher", L"Windows Alt+Tab", "NativeAltTab", false},
    {L"native-center", "pref-native-center", L"Windows 알림센터", "NativeNotifications", false},
    {L"native-quick", "pref-native-quick", L"Windows 빠른 설정", "NativeQuickSettings", false},
    {L"native-button", "pref-native-button", L"Windows 시작 버튼", "NativeStartButton", false},
    {L"notification-sync", "pref-notification-sync", L"알림 연동", "NotificationIntegration", true},
};

// QuickToggleOrder.Preferred.
const wchar_t* const kPreferred[] = {L"mute", L"theme", L"dnd", L"efficiency", L"wifi", L"bluetooth", L"manager", L"slider-scroll", L"numbers", L"awake",
                                     L"startup", L"animations", L"quick-share", L"ai-select", L"second-screen", L"devices", L"windows", L"capture", L"buds", L"blur",
                                     L"charge-motion", L"hover", L"running-dots", L"seconds", L"notification-popups", L"buds-popup", L"dock-theme", L"solid-dock",
                                     L"duo", L"window-drop", L"cover", L"charge-sound", L"emergency-exit", L"native-start", L"native-search",
                                     L"native-switcher", L"native-center", L"native-quick", L"native-button", L"notification-sync", L"storage-share",
                                     L"camera-share"};

Json settings;
std::map<std::wstring, std::wstring> installed;  // shortcut key -> AppsFolder id
bool windowsDark = false, startup = false;

bool Contains(const std::wstring& text, const wchar_t* part) {
    std::wstring a = text, b = part;
    CharLowerBuffW(a.data(), DWORD(a.size()));
    CharLowerBuffW(b.data(), DWORD(b.size()));
    return a.find(b) != std::wstring::npos;
}

// Shell.SamsungSettings / SamsungDevices / GalaxyBuds / SamsungFeature: by a part of the app id, else by name.
void FindApps() {
    struct Marker {
        const wchar_t *key, *id, *name, *other;
    };
    static const Marker markers[] = {{L"samsung-settings", L"SamsungSettings", L"삼성 설정", L"Samsung Settings"},
                                     {L"devices", L"SamsungMyDevices", L"주변 기기 연결", nullptr},
                                     {L"buds", L"SAMSUNGELECTRONICSCO.LTD.GalaxyBuds_", L"Galaxy Buds", L"갤럭시 버즈"},
                                     {L"ai-select", L"SmartSelect_", nullptr, nullptr},
                                     {L"quick-share", L"SamsungQuickShare", nullptr, nullptr},
                                     {L"bixby", L"SAMSUNGELECTRONICSCO.LTD.Bixby_", L"빅스비", L"Bixby"},
                                     {L"second-screen", L"SecondScreen", nullptr, nullptr},
                                     {L"storage-share", L"4438638898209", nullptr, nullptr},
                                     {L"camera-share", L"16297BCCB59BC", nullptr, nullptr}};
    installed.clear();
    auto apps = LoadCatalog();
    for (const auto& marker : markers) {
        std::wstring found, named;
        for (const auto& app : apps) {
            if (std::wstring_view(marker.key)==L"ai-select" ? ai_select::IsApp(app.appId) : Contains(app.appId, marker.id)) {
                found = app.appId;
                break;
            }
            if (named.empty() && ((marker.name && app.name == marker.name) || (marker.other && app.name == marker.other))) named = app.appId;
        }
        if (found.empty()) found = named;
        if (!found.empty()) installed[marker.key] = found;
    }
}

bool ReadWindowsDark() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light,
                 &size);
    return light == 0;
}

// AppTheme.Dark.
bool Dark() {
    int mode = int(settings["UITheme"].Number(0));
    if (mode < 0 || mode > 2) mode = 0;
    return mode == 2 || (mode != 1 && windowsDark);
}

}  // namespace

const toggles::Spec* toggles::Find(const std::wstring& key) {
    for (const auto& spec : kSpecs)
        if (key == spec.key) return &spec;
    return nullptr;
}

const std::vector<std::wstring>& toggles::Order() {
    static const std::vector<std::wstring> order = [] {
        std::vector<std::wstring> keys;
        auto add = [&keys](const std::wstring& key) {
            if (Find(key) && std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        };
        for (const wchar_t* key : kPreferred) add(key);
        for (const auto& spec : kSpecs) add(spec.key);
        return keys;
    }();
    return order;
}

bool toggles::DefaultOutside(const std::wstring& key) {
    for (const wchar_t* outside : {L"devices", L"windows", L"capture", L"buds", L"slider-scroll", L"bluetooth", L"wifi", L"night-light", L"media-screen", L"timer", L"stopwatch"})
        if (key == outside) return true;
    // Every settings switch (QuickSettingCatalog.All).
    const Spec* spec = Find(key);
    return spec && std::string(spec->icon).rfind("pref-", 0) == 0;
}

void toggles::Reload() {
    settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    windowsDark = ReadWindowsDark();
    otb_microphone_look();
    startup = logon::Enabled();
    FindApps();
}

bool toggles::Handles(const std::wstring& key) {
    return key != L"mute" && key != L"efficiency" && key != L"wifi" && key != L"bluetooth" && key != L"dnd" && Find(key);
}

bool toggles::On(const std::wstring& key) {
    const Spec* spec = Find(key);
    if (!spec) return false;
    if (spec->preference) return settings[spec->preference].Bool(spec->standard);
    if (key == L"theme") return Dark();
    if (key == L"awake") return otb_awake_left() != 0;
    if (key == L"microphone") return otb_microphone() == 1;
    if (key == L"startup") return startup;
    return false;
}

bool toggles::Available(const std::wstring& key) {
    for (const wchar_t* app : {L"devices", L"buds", L"ai-select", L"quick-share", L"bixby", L"second-screen", L"storage-share", L"camera-share"})
        if (key == app) return installed.count(key) != 0;
    return true;
}

std::wstring toggles::Caption(const std::wstring& key) {
    // QuickGridState: the settings switches and plain toggles say 켜짐 / 꺼짐; the Samsung features that report a link
    // say "연결 안 됨" (which device is linked is not read here yet); the others have no second line.
    const Spec* spec = Find(key);
    if (!spec) return L"";
    if (key == L"second-screen" || key == L"storage-share" || key == L"camera-share") return L"연결 안 됨";
    if (key == L"awake" && otb_awake_left() > 0) return rust::Take(otb_awake_words(rust::Lang()));
    if (spec->preference || key == L"theme" || key == L"awake" || key == L"startup" || key == L"microphone") return On(key) ? L"켜짐" : L"꺼짐";
    return L"";
}

std::string toggles::Invoke(const std::wstring& key) {
    const Spec* spec = Find(key);
    if (!spec) return "";
    if (spec->preference) {
        bool value = !On(key);
        if (!data::SetPreference(spec->preference, value)) return "";
        // QuickSettingCatalog "solid-dock" also sets the background kind.
        if (key == L"solid-dock") data::SetPreferenceNumber("DockBackgroundKind", value ? 1 : 0);
        settings.Set(spec->preference, Json::Of(value));
        return spec->preference;
    }
    if (key == L"theme") {
        int mode = Dark() ? 1 : 2;
        if (!data::SetPreferenceNumber("UITheme", mode)) return "";
        settings.Set("UITheme", Json::Of(double(mode)));
        return "UITheme";
    }
    if (key == L"awake") {
        otb_awake_set(On(key) ? 0 : -1);
    } else if (key == L"microphone") {
        otb_microphone_toggle(rust::Lang());
    } else if (key == L"startup") {
        logon::Set(!startup, GetCommandLineW() && wcsstr(GetCommandLineW(), L"--replace") != nullptr);
        startup = logon::Enabled();
    }
    return "";
}

bool toggles::SliderScroll() { return settings["QuickSliderScroll"].Bool(false); }

std::wstring toggles::AppFor(const std::wstring& key) {
    auto found = installed.find(key);
    return found == installed.end() ? L"" : found->second;
}

}  // namespace otb
