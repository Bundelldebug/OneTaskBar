#include "settings/SettingsArt.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <iterator>
#include <string_view>

#include "settings/SettingsPaint.h"
#include "ui/Glyphs.h"

// Which mark stands for a page, a group or a row, and its colour. Titles are compared as they are written in the code,
// before they are translated.

namespace otb::settings {

namespace {

struct Mark {
    const wchar_t* title;
    const char* icon;
};

// The pages and groups, and the rows whose words would lead to another mark.
constexpr Mark kNamed[] = {
    {L"일반", "settings"},
    {L"화면 구성", "desktops"},
    {L"알림 및 빠른 설정", "notification"},
    {L"활동 및 미디어", "play"},
    {L"모양 및 움직임", "pref-palette"},
    {L"배터리 및 기기", "battery"},
    {L"소프트웨어 정보", "pref-info"},
    // 일반
    {L"앱 이름 표시", "keyboard"},
    {L"고대비로 표시", "brightness"},
    {L"로그인", "user"},
    {L"로그인 시 자동 시작", "startup"},
    {L"휴식 알림", "pref-rest"},
    {L"오래 쓰면 쉬라고 알리기", "pref-rest"},
    {L"언어", "internet"},
    {L"색 모드", "pref-dock-theme"},
    {L"백업", "pref-archive"},
    {L"고급", "shield"},
    {L"관리자 권한 창", "shield"},
    {L"긴급 종료", "pref-emergency-exit"},
    {L"긴급 종료 단축키", "pref-emergency-exit"},
    {L"이전 버전 정리", "pref-trash"},
    // 화면 구성
    {L"작업표시줄", "pref-dock"},
    {L"데스크톱 스타일", "desktops"},
    {L"작업표시줄 동작", "pref-sliders"},
    {L"마우스와 키보드", "mouse"},
    {L"뒤 창 어둡게", "moon"},
    {L"사용 중인 창 뒤를 어둡게", "moon"},
    {L"사용 중인 창에 테두리 표시", "window"},
    {L"어두운 정도", "pref-sliders"},
    {L"더 어두운 정도", "pref-sliders"},
    {L"화면 모서리", "screenshot"},
    {L"왼쪽 위", "screenshot"},
    {L"오른쪽 위", "screenshot"},
    {L"왼쪽 아래", "screenshot"},
    {L"오른쪽 아래", "screenshot"},
    {L"작업표시줄 모양", "pref-palette"},
    {L"모니터와 크기", "second-screen"},
    {L"작업표시줄 배치", "pref-resize"},
    {L"위치와 배경", "photo"},
    {L"작업표시줄 버튼과 시계", "pref-native-button"},
    {L"수치와 실행 표시", "pref-numbers"},
    {L"작업표시줄 위젯", "pref-widgets"},
    {L"상단바와 아일랜드", "pref-island"},
    {L"다이나믹 아일랜드", "pref-island"},
    {L"상단 상태 표시줄", "pref-topbar"},
    {L"상단 상태 표시줄 위젯", "pref-widgets"},
    {L"일정 · 할 일 · 시스템", "calendar"},
    {L"세계 시각", "internet"},
    {L"세계 시각 도시", "internet"},
    {L"포인터로 열기", "pref-hover"},
    {L"상단바 홈", "home"},
    {L"클립보드", "clipboard"},
    {L"소리 출력", "audio-output"},
    {L"시작과 검색", "search"},
    {L"시작 화면에 휴대폰 영역 표시", "phone"},
    {L"시작 화면에 미디어 표시", "play"},
    {L"독의 시작 버튼", "windows-start"},
    {L"키보드 시작 키", "keyboard"},
    {L"검색 버튼", "search"},
    {L"검색 버튼 표시", "search"},
    {L"창 전환", "pref-native-switcher"},
    {L"Alt+Tab 창 전환", "pref-native-switcher"},
    {L"Alt를 누르고 끌어 창 옮기기", "pref-resize"},
    {L"앱 정리", "folder"},
    {L"앱 자동 폴더 정리", "folder"},
    {L"Windows 시작 메뉴 폴더로 정리", "folder"},
    {L"바탕화면 위젯", "pref-widgets"},
    {L"바탕화면 위젯 표시", "pref-widgets"},
    {L"위젯 배치", "pref-widgets"},
    {L"위젯 재질", "pref-glass"},
    {L"위젯 색 모드", "pref-dock-theme"},
    {L"시계", "pref-clock"},
    {L"듀얼 시계 도시", "pref-clock"},
    {L"날씨 위치", "pref-weather"},
    {L"PC 위치 자동 사용", "pref-weather"},
    {L"리마인더 · Google Tasks", "pref-check"},
    // 알림 및 빠른 설정
    {L"알림", "notification"},
    {L"알림 글로우", "brightness"},
    {L"알림 글로우를 앱 아이콘 색으로", "brightness"},
    {L"알림 표시 점", "record"},
    {L"알림센터", "pref-native-center"},
    {L"One Taskbar 알림 팝업", "pref-notification-popups"},
    {L"사용자 알림음", "volume"},
    {L"빠른 설정과 패널", "pref-native-quick"},
    {L"패널과 창 전환", "pref-native-quick"},
    {L"빠른 설정", "pref-native-quick"},
    {L"데스크톱 전환", "dock-desktops"},
    {L"창이 가릴 때만 숨기기", "desktops"},
    {L"모니터를 다시 연결하면 창 자리 되돌리기", "second-screen"},
    {L"방금 찍은 화면 캡처 보여 주기", "screenshot"},
    {L"다중 데스크톱 버튼 표시", "dock-desktops"},
    {L"숨겨진 트레이 아이콘", "up"},
    {L"입력", "keyboard"},
    {L"슬라이더 스크롤 조절", "scroll"},
    {L"Caps Lock · Num Lock 상태 알림", "keyboard"},
    {L"Ctrl 두 번으로 마우스 찾기", "mouse"},
    {L"마우스 클릭 표시", "mouse"},
    {L"누른 단축키 표시", "keyboard"},
    // 활동 및 미디어
    {L"라이브 액티비티", "pref-sparkle"},
    {L"라이브 액티비티 표시", "pref-sparkle"},
    {L"Now Bar 표시 방식", "pref-sliders"},
    {L"라이브 액티비티 스타일", "pref-palette"},
    {L"Now Bar 항목", "pref-check"},
    {L"테스트", "pref-sliders"},
    {L"더미 미디어 플레이어", "play"},
    {L"미디어 앱 전환", "motion"},
    {L"디스코드 통화 중", "call"},
    {L"휴대폰 통화", "call"},
    {L"다운로드와 파일 복사", "pref-download"},
    {L"마이크·카메라 사용 중", "microphone"},
    {L"블루투스 기기 연결", "earbuds"},
    {L"방해 금지", "dnd"},
    {L"스팀 다운로드", "gamepad"},
    {L"퀵 쉐어", "quick-share"},
    {L"Prism 오버라이드", "headphones"},
    {L"빅스비", "microphone"},
    {L"로그인 코드", "pref-key"},
    {L"머물면 펼치기", "pref-hover"},
    {L"미디어와 전체화면", "headphones"},
    {L"전체화면 미디어", "screenshot"},
    {L"접힌 화면 위젯", "pref-widgets"},
    {L"빠른 실행 버튼", "bolt"},
    {L"YouTube 커버", "pref-cover"},
    // 모양 및 움직임
    {L"모양", "pref-palette"},
    {L"화면 더 어둡게", "moon"},
    {L"화면을 더 어둡게", "moon"},
    {L"블러와 유리 효과", "pref-glass"},
    {L"앱 아이콘", "apps"},
    {L"스퀘어클 앱 아이콘", "smart-select"},
    {L"상태 영역", "wifi"},
    {L"배경", "photo"},
    {L"뒤쪽 글로우", "brightness"},
    {L"움직임", "motion"},
    {L"화면 전환", "motion"},
    {L"플루이드 속도", "stopwatch"},
    {L"플루이드 애니메이션", "motion"},
    {L"UI 버전", "pref-layers"},
    {L"60Hz 모드", "show-desktop"},
    // 배터리 및 기기
    {L"충전 효과", "pref-charge-motion"},
    {L"충전 애니메이션", "pref-charge-motion"},
    {L"충전 연결음", "pref-charge-sound"},
    {L"배터리 알림", "battery"},
    {L"외장 모니터", "second-screen"},
    {L"전력 표시", "bolt"},
    {L"PC 전력 실시간 표시", "bolt"},
    {L"전력 5초 평균 표시", "stopwatch"},
    {L"성능과 전력", "task-manager"},
    {L"배터리 표시", "battery-plain"},
    {L"블루투스와 Galaxy Buds", "bluetooth"},
    {L"Galaxy Buds 연결 팝업", "pref-buds-popup"},
    // 소프트웨어 정보
    {L"앱 정보", "pref-info"},
    {L"업데이트", "rotation"},
    {L"베타 버전 받기", "pref-download"},
    {L"달력", "calendar"},
    {L"Galaxy Buds", "earbuds"},
    {L"화면 캡처", "screenshot"},
    {L"작업 관리자", "task-manager"},
    {L"One TaskBar 설정", "settings"},
    {L"터치 키보드", "keyboard"},
    {L"캐스트", "cast"},
    {L"바탕화면 보기", "show-desktop"},
    {L"바탕화면 보기 버튼", "show-desktop"},
    {L"CPU 사용률", "task-manager"},
    {L"메모리 사용률", "task-manager"},
    {L"네트워크 속도", "network"},
};

// The first of these words in a title decides; the particular ones stand before the general.
constexpr Mark kWords[] = {
    {L"답변 중", "pref-sparkle"}, {L"응답 중", "pref-sparkle"}, {L"입력 언어", "keyboard"}, {L"폴더", "folder"}, {L"윤곽선", "window"},
    {L"모서리", "window"},      {L"모니터", "second-screen"}, {L"디스플레이", "second-screen"}, {L"위젯", "pref-widgets"}, {L"충전", "pref-charge-motion"},
    {L"배터리", "battery"},     {L"전력", "bolt"},           {L"(W)", "bolt"},          {L"버즈", "earbuds"},      {L"Buds", "earbuds"},
    {L"블루투스", "bluetooth"}, {L"알림음", "volume"},       {L"음량", "volume"},       {L"볼륨", "volume"},       {L"소리", "volume"},
    {L"알림", "notification"},  {L"커버", "pref-cover"},     {L"애니메이션", "motion"}, {L"효과", "motion"},       {L"전환", "motion"},
    {L"속도", "stopwatch"},     {L"미디어", "play"},         {L"음악", "play"},         {L"검색", "search"},       {L"휴대폰", "phone"},
    {L"시계", "pref-clock"},    {L"시각", "pref-clock"},     {L"달력", "calendar"},     {L"일정", "calendar"},     {L"할 일", "pref-check"},
    {L"리마인더", "pref-check"}, {L"날씨", "pref-weather"},  {L"화면 사용 시간", "stopwatch"}, {L"집중", "focus"},  {L"시스템", "task-manager"},
    {L"글로우", "brightness"},  {L"밝기", "brightness"},     {L"수치", "pref-numbers"}, {L"어둡게", "moon"},       {L"블러", "pref-glass"},
    {L"흐림", "pref-glass"},    {L"글래스", "pref-glass"},   {L"재질", "pref-glass"},   {L"색 모드", "pref-dock-theme"}, {L"색", "pref-palette"},
    {L"배경", "photo"},         {L"아이콘", "apps"},         {L"로고", "windows-start"}, {L"관리자", "shield"},    {L"휠", "scroll"},
    {L"클릭", "mouse"},         {L"메뉴", "mouse"},          {L"Win+", "keyboard"},     {L"드래그", "pref-window-drop"}, {L"숨기", "pref-hidden"},
    {L"최대화", "pref-resize"}, {L"전체화면", "screenshot"}, {L"크기", "pref-resize"},  {L"너비", "pref-resize"},  {L"정렬", "pref-sliders"},
    {L"실행 중", "pref-running-dots"}, {L"호버", "pref-hover"}, {L"확대", "pref-hover"}, {L"미리보기", "pref-native-switcher"}, {L"아일랜드", "pref-island"},
    {L"헤드라인", "pref-island"}, {L"상단바", "pref-topbar"}, {L"작업표시줄", "pref-dock"}, {L"독", "pref-dock"},  {L"버튼", "pref-native-button"},
    {L"표시", "pref-eye"},
};

struct Tone {
    UINT32 colour;
    std::string_view icons;  // parted by spaces
};

constexpr Tone kTones[] = {
    {0x2563EB, " settings pref-info rotation user startup search pref-sliders pref-numbers pref-check home "},
    {0x0D9488, " desktops window pref-dock pref-topbar pref-island pref-widgets pref-resize pref-native-button second-screen show-desktop dock-desktops pref-solid-dock pref-window-drop windows-start pref-running-dots "},
    {0x7C3AED, " photo pref-palette pref-dock-theme pref-glass pref-layers smart-select apps pref-native-switcher pref-native-quick "},
    {0xDB2777, " motion pref-sparkle pref-hover pref-cover "},
    {0xEA580C, " notification pref-notification-popups pref-native-center pref-rest record "},
    {0xDC2626, " play headphones volume audio-output pref-emergency-exit microphone dnd "},
    {0x059669, " battery battery-plain bolt pref-charge-motion pref-charge-sound call quick-share pref-download "},
    {0xD97706, " calendar pref-clock stopwatch focus brightness folder pref-key "},
    {0x0284C7, " internet pref-weather bluetooth earbuds pref-buds-popup phone network wifi cast "},
    {0x475569, " shield keyboard mouse scroll moon pref-trash pref-archive task-manager screenshot up pref-eye pref-hidden clipboard gamepad "},
};

// Marks that were asked for and that nothing draws, for the check.
std::string unknown;

void Glyph(ID2D1DeviceContext* context, const char* icon, D2D1_COLOR_F color, D2D1_POINT_2F center, float size) {
    if (!glyphs::Draw(context, icon, color, center, size) && unknown.find(icon) == std::string::npos) (unknown += icon) += ' ';
}

}  // namespace

const char* IconOf(const std::wstring& title, const char* fallback) {
    for (const auto& mark : kNamed)
        if (title == mark.title) return mark.icon;
    for (const auto& mark : kWords)
        if (title.find(mark.title) != std::wstring::npos) return mark.icon;
    return fallback && *fallback ? fallback : "pref-sliders";
}

const std::string& UnknownIcons() { return unknown; }

D2D1_COLOR_F BadgeColor(const char* icon) {
    const std::string name = " " + std::string(icon ? icon : "") + " ";
    for (const auto& tone : kTones)
        if (tone.icons.find(name) != std::string_view::npos) return Rgb(tone.colour);
    return Rgb(colour::kSettingsAccent);
}

void DrawIcon(ID2D1DeviceContext* context, const char* icon, D2D1_COLOR_F color, D2D1_POINT_2F center, float size) {
    if (context && icon && *icon) Glyph(context, icon, color, center, size);
}

void DrawColorBadge(ID2D1DeviceContext* context, const char* icon, D2D1_POINT_2F center, float size) {
    if (!context || !icon || size < 8.f) return;
    const float half = size * .5f;
    const auto box = D2D1::RectF(center.x - half, center.y - half, center.x + half, center.y + half);
    const auto base = BadgeColor(icon);
    const auto light = [](float part) { return std::min(1.f, part * 1.1f + .05f); };
    Gradient(context, box, size * .32f, D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom), D2D1::ColorF(light(base.r), light(base.g), light(base.b)), base);
    Glyph(context, icon, Rgb(colour::kWhite), center, size * .58f);
}

void DrawRowBadge(ID2D1DeviceContext* context, const char* icon, D2D1_POINT_2F center, float size, bool dark) {
    if (!context || !icon) return;
    const float half = size * .5f;
    auto ink = BadgeColor(icon), tint = ink;
    tint.a = dark ? .30f : .12f;
    Fill(context, D2D1::RectF(center.x - half, center.y - half, center.x + half, center.y + half), size * .32f, tint);
    if (dark) ink = D2D1::ColorF(ink.r * .5f + .5f, ink.g * .5f + .5f, ink.b * .5f + .5f);
    Glyph(context, icon, ink, center, size * .62f);
}

}  // namespace otb::settings
