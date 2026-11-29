#include "settings/SettingsWindow.h"

#include <windowsx.h>

#include <algorithm>

#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {

using draw::Label;
using draw::TextHeight;

namespace {

// DIPs, from the C# WelcomeWindow (1000 x 740, margin 28 24 28 20) and SettingsPages.
constexpr float kLeft = 28, kTop = 24, kRight = 28, kBottom = 20, kHeader = 80, kList = 300, kGutter = 22;
constexpr float kEntry = 60, kCardRadius = 30, kPad = 4, kCardGap = 14;
constexpr int kCloseSpot = 1, kExitSpot = 2, kEntrySpot = 100, kRowSpot = 200, kOnSpot = 300, kVersionSpot = 400;
// UIVersions: the choices and what each says. The Fluid UI is a beta (its panels do not unfold from the dock yet).
constexpr int kVersions[] = {85, 90, 95, 100};
const wchar_t* const kVersionNames[] = {L"8.5", L"9.0", L"9.5", L"플루이드"};
constexpr float kVersionWidth = 280;
const wchar_t* const kVersionNotes[] = {
    L"묶음 중심의 기본 빠른 설정입니다. 밝기·음량과 보조 버튼이 같은 줄에 표시됩니다.",
    L"항목별 이동·크기 조절과 독립된 보조 버튼을 지원합니다. 미디어에 웨이브 재생바가 표시됩니다.",
    L"9.0의 배치를 유지하면서 실시간 배경 블러와 유리 가장자리 굴절·반사를 적용합니다.",
    L"베타 · 9.5 다음 인터페이스입니다. 모든 패널의 유리 아래에 따뜻한 빛이 고이고 테두리가 빛을 받습니다."};
int VersionIndex(int version) { return version >= 100 ? 3 : version >= 95 ? 2 : version >= 90 ? 1 : 0; }

D2D1_COLOR_F Rgb(UINT32 value, float alpha = 1) { return D2D1::ColorF(value, alpha); }
const D2D1_COLOR_F kSurface = Rgb(0xF3F3F6), kCard = Rgb(0xFFFFFF), kStroke = Rgb(0xE2E2E6), kText = Rgb(0x161619), kMuted = Rgb(0x5A5A64),
                   kAccent = Rgb(0x3478FD), kAccentLight = Rgb(0xE9EDF5);

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

SettingsWindow::SettingsWindow() : surface(L"One TaskBar 설정", false) {
    // An ordinary window, unlike the panels: it takes the keyboard and others may cover it.
    LONG_PTR style = GetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE);
    SetWindowLongPtrW(surface.Handle(), GWL_EXSTYLE, style & ~LONG_PTR(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW));
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });

    auto toggle = [](const char* key, const wchar_t* title, const wchar_t* description, bool fallback) {
        return Row{Kind::Toggle, key, title, description, fallback, nullptr, nullptr};
    };
    auto note = [](const wchar_t* title, const wchar_t* description) { return Row{Kind::Note, nullptr, title, description, false, nullptr, nullptr}; };
    auto segment = [](const char* key, const wchar_t* title, const wchar_t* description, std::vector<std::wstring> options) {
        Row row{Kind::Segment, key, title, description, false, nullptr, nullptr};
        row.number = 0;
        row.options = std::move(options);
        return row;
    };
    auto shortcut = [](const wchar_t* item, const wchar_t* title) {
        Row row{Kind::Item, "DockStatusItems", title, L"상태 캡슐에 바로가기를 표시합니다 (최대 4개)", false, nullptr, nullptr};
        row.item = item;
        return row;
    };
    // Names, order, icons and colours as the C# window.
    sections = {
        {L"다이나믹 아일랜드와 상단바", "message", 0x3478FD,
         {toggle("TopStatusBar", L"상단 상태 표시줄", L"화면 위에 시계·알림·네트워크·배터리를 표시합니다", false),
          toggle("DynamicIsland", L"다이나믹 아일랜드", L"충전·음량을 화면 위쪽에 표시합니다", false)}},
        {L"화면", "brightness", 0xEF741D,
         {Row{Kind::Version, "UIVersion", L"UI 버전", L"", false, nullptr, nullptr},
          segment("UITheme", L"화면 모드", L"패널의 밝은 화면과 어두운 화면", {L"Windows", L"라이트", L"다크"}),
          toggle("SquircleIcons", L"스퀘어클 앱 아이콘", L"독·시작·앱·검색에 적용합니다. 이미 스퀘어클인 아이콘은 유지합니다", false),
          segment("DockClockMode", L"시계 표시", L"상태 캡슐 시계에 표시할 내용", {L"시간·날짜", L"시간", L"날짜"}),
          toggle("DexDesktop", L"Dex 데스크톱", L"화면 아래를 가로지르는 Dex 작업 표시줄과 상단 상태 표시줄을 사용합니다 (UI 9.5 이상)", false),
          Row{Kind::Stepper, "DockScalePercent", L"작업표시줄 크기", L"60%에서 140% 사이에서 5%씩 바꿉니다", false, nullptr, nullptr},
          toggle("DockSearchButton", L"검색 버튼 표시", L"독 왼쪽의 검색 버튼을 표시합니다", true),
          toggle("DockDesktopsButton", L"다중 데스크톱 버튼 표시", L"독 왼쪽의 데스크톱 전환 · 작업 보기 버튼을 표시합니다", true),
          toggle("MaximizedBehindDock", L"최대화 창을 작업표시줄 뒤까지 확장", L"최대화한 앱이 화면 가장자리까지 채우고 작업표시줄이 그 위에 표시됩니다", false),
          toggle("SliderValueNumbers", L"밝기·음량 수치 표시", L"조절바 끝에 현재 값을 표시합니다", false),
          toggle("Hover", L"호버 확대", L"마우스를 올린 앱 아이콘과 시작 버튼을 확대합니다", true),
          toggle("RunningDots", L"실행 중인 앱 표시", L"아이콘 아래에 실행 상태를 표시합니다", true),
          toggle("Seconds", L"시계 초 표시", L"상태 캡슐 시계에 초를 표시합니다", true),
          toggle("Animations", L"부드러운 전환", L"패널 열기와 닫기 애니메이션을 사용합니다", true),
          toggle("ChargeAnimation", L"충전 애니메이션", L"연결할 때 배터리 아이콘이 커졌다가 돌아옵니다", true),
          shortcut(L"bluetooth", L"블루투스"), shortcut(L"buds", L"Galaxy Buds"), shortcut(L"calendar", L"달력"), shortcut(L"capture", L"화면 캡처"),
          shortcut(L"manager", L"작업 관리자"), shortcut(L"settings", L"One TaskBar 설정"), shortcut(L"touch-keyboard", L"터치 키보드"),
          shortcut(L"cast", L"캐스트"), shortcut(L"desktop", L"바탕화면 보기")}},
        {L"패널 선택", "message", 0x7868CF,
         {Row{Kind::Choice, "NativeNotifications", L"알림 팝업", L"Windows 알림이 뜨는 모양", false, L"One TaskBar", L"Windows"},
          Row{Kind::Choice, "NativeTaskView", L"데스크톱 전환", L"독 버튼과 Win+Tab에서 열 화면", false, L"One TaskBar", L"Windows"},
          Row{Kind::Choice, "NativeAltTab", L"Alt+Tab 창 전환", L"작업표시줄 대체 모드에서 사용할 창 전환 화면", false, L"One TaskBar", L"Windows"},
          toggle("QuickSliderScroll", L"슬라이더 스크롤 조절", L"밝기·음량·재생 위치 위에서 휠이나 트랙패드 스크롤로 값을 바꿉니다", false),
          toggle("NotificationBadge", L"알림 표시 점", L"독의 시계 위에 받은 알림 수를 작은 점으로 표시합니다. 알림센터를 열면 사라집니다", true)}},
        {L"바탕화면 위젯", "apps", 0x55AF39,
         {toggle("DesktopWidgets", L"바탕화면 위젯", L"바탕화면에 배치한 위젯을 표시합니다", false),
          toggle("WeatherAutoLocation", L"PC 위치 자동 사용", L"Windows 위치 서비스로 찾은 대략의 좌표로 날씨를 조회합니다", false)}},
        {L"미디어 플레이어", "play", 0x6D63B9,
         {toggle("ShowNowBar", L"작업표시줄 미디어 캡슐 표시", L"작업표시줄 옆에 재생 중인 미디어를 표시합니다", true),
          Row{Kind::Choice, "NowBarLargeCover", L"미디어 플레이어 펼침 스타일", L"큰 커버는 앨범 이미지를 위로 펼쳐 표시합니다", false, L"기본",
              L"큰 커버"}}},
        {L"소프트웨어 정보", "settings", 0xDA9B20,
         {note(L"One TaskBar 네이티브 (C++)", L"여기에 없는 설정은 아직 네이티브 버전으로 옮기지 않았습니다. 저장한 값은 C# 앱과 같은 설정 파일을 씁니다."),
          note(L"C# 앱으로 돌아가기", L"저장소의 native\\tools\\Switch-ToCSharp.ps1 을 실행합니다.")}},
    };
}

void SettingsWindow::Load() {
    Json settings;
    data::Load(L"settings.json", settings);
    for (auto& section : sections)
        for (auto& row : section.rows)
            if (row.kind == Kind::Version) {
                row.number = int(settings[row.key].Number(85));
                row.description = kVersionNotes[VersionIndex(row.number)];
            } else if (row.kind == Kind::Stepper) {
                row.number = std::clamp(int(settings[row.key].Number(100)), 60, 140);
            } else if (row.kind == Kind::Segment) {
                row.number = std::clamp(int(settings[row.key].Number(0)), 0, int(row.options.size()) - 1);
            } else if (row.kind == Kind::Item) {
                row.value = false;
                for (const auto& entry : settings[row.key].Items())
                    if (entry.String() == row.item) row.value = true;
            } else if (row.key) {
                row.value = settings[row.key].Bool(row.fallback);
            }
}

void SettingsWindow::Open() {
    status.clear();
    Load();
    if (!surface.Visible()) {
        Place();
        surface.Show();
    }
    SetWindowPos(surface.Handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(surface.Handle());
    Render();
}

void SettingsWindow::Place() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float s = surface.Scale();
    width = std::min(1000.f, (info.rcWork.right - info.rcWork.left) / s);
    height = std::min(740.f, (info.rcWork.bottom - info.rcWork.top) / s);
    int w = int(width * s + .5f), h = int(height * s + .5f);
    surface.Place(info.rcWork.left + (info.rcWork.right - info.rcWork.left - w) / 2, info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - h) / 2, w, h);
    // Surface places panels above everything; this one is an ordinary window.
    SetWindowPos(surface.Handle(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    surface.SetInputArea(D2D1::RectF(0, 0, width, height));
}

void SettingsWindow::Render() {
    surface.Draw([this](ID2D1DeviceContext* context) {
        spots.clear();
        Fill(context, D2D1::RectF(0, 0, width, height), 28, kSurface);
        Label(context, L"설정", 32, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, D2D1::RectF(kLeft + 7, kTop, 400, kTop + 68), kText, false);
        D2D1_RECT_F close = D2D1::RectF(width - kRight - 36, kTop + 16, width - kRight, kTop + 52);
        if (hover == kCloseSpot) Fill(context, close, 18, kAccentLight);
        glyphs::Draw(context, "close", kText, D2D1::Point2F((close.left + close.right) / 2, (close.top + close.bottom) / 2), 19);
        spots.push_back({close, kCloseSpot});

        // The category cards, three to a card, and "One TaskBar 종료" below.
        float y = kTop + kHeader;
        for (size_t start = 0; start < sections.size(); start += 3) {
            size_t end = std::min(sections.size(), start + 3);
            float tall = float(end - start) * kEntry + 2 * kPad;
            Fill(context, D2D1::RectF(kLeft, y, kLeft + kList, y + tall), kCardRadius, kCard);
            float row = y + kPad;
            for (size_t i = start; i < end; ++i, row += kEntry) {
                const auto& section = sections[i];
                D2D1_RECT_F entry = D2D1::RectF(kLeft + kPad, row, kLeft + kList - kPad, row + kEntry);
                if (int(i) == page || hover == kEntrySpot + int(i))
                    Fill(context, D2D1::RectF(entry.left + 3, entry.top + 2, entry.right - 3, entry.bottom - 2), 22, kAccentLight);
                float cx = entry.left + 12 + 19, cy = row + kEntry / 2;
                Fill(context, D2D1::RectF(cx - 19, cy - 19, cx + 19, cy + 19), 19, Rgb(section.color));
                glyphs::Draw(context, section.icon, Rgb(0xFFFFFF), D2D1::Point2F(cx, cy), 21);
                Label(context, section.name, 16, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(entry.left + 60, row, entry.right - 6, row + kEntry), kText, false);
                spots.push_back({entry, kEntrySpot + int(i)});
            }
            y += tall + kCardGap;
        }
        D2D1_RECT_F exit = D2D1::RectF(kLeft, y, kLeft + kList, y + 74 + 2 * kPad);
        Fill(context, exit, kCardRadius, hover == kExitSpot ? kAccentLight : kCard);
        D2D1_COLOR_F red = Rgb(0xC52E40);
        glyphs::Draw(context, "power", red, D2D1::Point2F(exit.left + 31, (exit.top + exit.bottom) / 2), 23);
        Label(context, L"One TaskBar 종료", 17, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(exit.left + 65, exit.top + 16, exit.right - 12, exit.top + 40), red, false);
        Label(context, L"Windows 작업표시줄을 복원합니다", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(exit.left + 65, exit.top + 44, exit.right - 12, exit.top + 62), kMuted, false);
        spots.push_back({exit, kExitSpot});

        Page(context, D2D1::RectF(kLeft + kList + kGutter, kTop + kHeader, width - kRight, height - kBottom));
    });
}

void SettingsWindow::Page(ID2D1DeviceContext* context, const D2D1_RECT_F& area) {
    const Section& section = sections[size_t(page)];
    context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float y = area.top - scroll, right = area.right - 9;
    Label(context, section.name, 28, DWRITE_FONT_WEIGHT_BOLD, Align::Leading, D2D1::RectF(area.left + 8, y, right, y + 40), kText, false);
    y += 54;
    // Each row: title 15 semibold over the description 13, the control at the right (58 for a toggle, 218 for a choice).
    auto controlWidth = [](Kind kind) { return kind == Kind::Toggle ? 58.f + 18 : kind == Kind::Choice ? 218.f + 18 : kind == Kind::Version ? kVersionWidth + 18 : kind == Kind::Stepper ? 150.f + 18 : kind == Kind::Segment ? 300.f + 18 : kind == Kind::Item ? 58.f + 18 : 0.f; };
    std::vector<float> described, heights;
    float total = 2 * kPad;
    for (const auto& row : section.rows) {
        float words = right - area.left - 2 * (kPad + 15) - controlWidth(row.kind);
        float text = TextHeight(row.description, 13, DWRITE_FONT_WEIGHT_NORMAL, words, 200);
        float tall = std::max(54.f, 25 + text) + 26;
        described.push_back(text);
        heights.push_back(tall);
        total += tall;
    }
    Fill(context, D2D1::RectF(area.left, y, right, y + total), kCardRadius, kCard);
    float top = y + kPad;
    for (size_t i = 0; i < section.rows.size(); ++i) {
        const Row& row = section.rows[i];
        float tall = heights[i], left = area.left + kPad + 15, end = right - kPad - 15;
        if (i) Fill(context, D2D1::RectF(area.left + 20, top - .3f, right - 20, top + .3f), 0, kStroke);
        float textRight = end - controlWidth(row.kind);
        float textTop = top + (tall - 25 - described[i]) / 2;
        Label(context, row.title, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, textTop, textRight, textTop + 20), kText,
              false);
        Label(context, row.description, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(left, textTop + 25, textRight, textTop + 27 + described[i]), kMuted, true, true);
        float middle = top + tall / 2;
        if (row.kind == Kind::Toggle || row.kind == Kind::Item) {
            // ToggleSwitch: a 48 x 26 track with a 10 radius knob.
            D2D1_RECT_F box = D2D1::RectF(end - 48, middle - 14, end, middle + 14);
            Fill(context, D2D1::RectF(box.left, box.top + 1, box.right, box.bottom - 1), 13, row.value ? kAccent : Rgb(0x9E9EA6));
            float knob = box.left + 14 + (row.value ? 20 : 0);
            Fill(context, D2D1::RectF(knob - 10, middle - 10, knob + 10, middle + 10), 10, Rgb(0xFFFFFF));
            spots.push_back({box, kRowSpot + int(i)});
        } else if (row.kind == Kind::Choice) {
            D2D1_RECT_F frame = D2D1::RectF(end - 218, middle - 23, end, middle + 23);
            Fill(context, frame, 23, kSurface);
            float half = (218 - 4) / 2.f;
            for (int option = 0; option < 2; ++option) {
                D2D1_RECT_F button = D2D1::RectF(frame.left + 3 + option * half, frame.top + 3, frame.left + 1 + (option + 1) * half, frame.bottom - 3);
                bool selected = row.value == (option == 1);
                if (selected) Fill(context, button, 20, kAccent);
                Label(context, option ? row.on : row.off, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, button,
                      selected ? Rgb(0xFFFFFF) : kText, false);
                spots.push_back({button, (option ? kOnSpot : kRowSpot) + int(i)});
            }
        } else if (row.kind == Kind::Stepper) {
            D2D1_RECT_F frame = D2D1::RectF(end - 150, middle - 23, end, middle + 23);
            Fill(context, frame, 23, kSurface);
            D2D1_RECT_F less = D2D1::RectF(frame.left + 3, frame.top + 3, frame.left + 43, frame.bottom - 3);
            D2D1_RECT_F more = D2D1::RectF(frame.right - 43, frame.top + 3, frame.right - 3, frame.bottom - 3);
            Label(context, L"−", 20, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, less, kText, false);
            Label(context, L"+", 20, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, more, kText, false);
            Label(context, std::to_wstring(row.number) + L"%", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                  D2D1::RectF(less.right, frame.top, more.left, frame.bottom), kText, false);
            spots.push_back({less, kRowSpot + int(i)});
            spots.push_back({more, kOnSpot + int(i)});
        } else if (row.kind == Kind::Segment) {
            D2D1_RECT_F frame = D2D1::RectF(end - 300, middle - 23, end, middle + 23);
            Fill(context, frame, 23, kSurface);
            float part = (300 - 6) / float(row.options.size());
            for (int option = 0; option < int(row.options.size()); ++option) {
                D2D1_RECT_F button = D2D1::RectF(frame.left + 3 + option * part, frame.top + 3, frame.left + 3 + (option + 1) * part - 1, frame.bottom - 3);
                bool selected = row.number == option;
                if (selected) Fill(context, button, 20, kAccent);
                Label(context, row.options[option], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, button, selected ? Rgb(0xFFFFFF) : kText, false);
                spots.push_back({button, kVersionSpot + int(i) * 4 + option});
            }
        } else if (row.kind == Kind::Version) {
            D2D1_RECT_F frame = D2D1::RectF(end - kVersionWidth, middle - 23, end, middle + 23);
            Fill(context, frame, 23, kSurface);
            float part = (kVersionWidth - 6) / 4;
            for (int option = 0; option < 4; ++option) {
                D2D1_RECT_F button = D2D1::RectF(frame.left + 3 + option * part, frame.top + 3, frame.left + 3 + (option + 1) * part - 1, frame.bottom - 3);
                bool selected = VersionIndex(row.number) == option;
                if (selected) Fill(context, button, 20, kAccent);
                Label(context, kVersionNames[option], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, button, selected ? Rgb(0xFFFFFF) : kText, false);
                spots.push_back({button, kVersionSpot + int(i) * 4 + option});
            }
        }
        top += tall;
    }
    y += total + kCardGap;
    if (!status.empty()) {
        Label(context, status, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(area.left + 8, y, right, y + 40), Rgb(0xC52E40), true,
              true);
        y += 40;
    }
    extent = y + scroll - area.bottom;
    context->PopAxisAlignedClip();
}

int SettingsWindow::HitTest(float x, float y) const {
    for (const auto& spot : spots)
        if (x >= spot.rect.left && x < spot.rect.right && y >= spot.rect.top && y < spot.rect.bottom) return spot.id;
    return -1;
}

void SettingsWindow::Click(int id) {
    if (id == kCloseSpot) {
        surface.Hide();
        return;
    }
    if (id == kExitSpot) {
        PostQuitMessage(0);
        return;
    }
    if (id >= kEntrySpot && id < kRowSpot) {
        page = id - kEntrySpot;
        scroll = 0;
        status.clear();
        Render();
        return;
    }
    if (id < kRowSpot) return;
    if (id >= kVersionSpot) {
        size_t index = size_t(id - kVersionSpot) / 4;
        int option = (id - kVersionSpot) % 4;
        if (index >= sections[size_t(page)].rows.size()) return;
        Row& row = sections[size_t(page)].rows[index];
        if (row.kind == Kind::Segment) {
            if (row.number == option) return;
            if (!data::SetPreferenceNumber(row.key, option)) {
                status = data::CSharpRunning() ? L"C# One TaskBar가 켜져 있어 저장하지 않았습니다" : L"설정을 저장하지 못했습니다";
                Render();
                return;
            }
            row.number = option;
            status.clear();
            Log("settings", std::string(row.key) + "=" + std::to_string(option));
            Render();
            if (changed) changed(row.key);
            return;
        }
        if (VersionIndex(row.number) == option) return;
        if (!data::SetPreferenceNumber(row.key, kVersions[option])) {
            status = data::CSharpRunning() ? L"C# One TaskBar가 켜져 있어 저장하지 않았습니다" : L"설정을 저장하지 못했습니다";
            Render();
            return;
        }
        row.number = kVersions[option];
        row.description = kVersionNotes[option];
        status.clear();
        Log("settings", std::string(row.key) + "=" + std::to_string(row.number));
        Render();
        if (changed) changed(row.key);
        return;
    }
    bool on = id >= kOnSpot;
    size_t index = size_t(id - (on ? kOnSpot : kRowSpot));
    if (index >= sections[size_t(page)].rows.size()) return;
    Row& row = sections[size_t(page)].rows[index];
    if (row.kind == Kind::Stepper) {
        int next = std::clamp(row.number + (on ? 5 : -5), 60, 140);
        if (next == row.number) return;
        if (!data::SetPreferenceNumber(row.key, next)) {
            status = data::CSharpRunning() ? L"C# One TaskBar가 켜져 있어 저장하지 않았습니다" : L"설정을 저장하지 못했습니다";
            Render();
            return;
        }
        row.number = next;
        status.clear();
        Log("settings", std::string(row.key) + "=" + std::to_string(next));
        Render();
        if (changed) changed(row.key);
        return;
    }
    bool value = row.kind == Kind::Toggle || row.kind == Kind::Item ? !row.value : on;
    if (value == row.value) return;
    if (!(row.kind == Kind::Item ? data::SetStatusItem(row.item, value) : data::SetPreference(row.key, value))) {
        status = data::CSharpRunning() ? L"C# One TaskBar가 켜져 있어 저장하지 않았습니다" : L"설정을 저장하지 못했습니다";
        Render();
        return;
    }
    row.value = value;
    status.clear();
    Log("settings", std::string(row.key) + (value ? "=1" : "=0"));
    // A fifth shortcut pushed one out: read the switches again.
    if (row.kind == Kind::Item) Load();
    Render();
    if (changed) changed(row.key);
}

bool SettingsWindow::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface.Scale();
    float x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
    result = 0;
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_ACTIVATE;
        return true;
    case WM_NCHITTEST: {
        // The header drags the window (DragSettingsHeader).
        POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(surface.Handle(), &at);
        float px = at.x / s, py = at.y / s;
        result = py <= 92 && HitTest(px, py) < 0 ? HTCAPTION : HTCLIENT;
        return true;
    }
    case WM_MOUSEMOVE: {
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitTest(x, y);
        if (next != hover) {
            hover = next;
            Render();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != -1) {
            hover = -1;
            Render();
        }
        return true;
    case WM_LBUTTONDOWN:
        down = HitTest(x, y);
        SetCapture(surface.Handle());
        return true;
    case WM_LBUTTONUP: {
        int was = down;
        down = -1;
        ReleaseCapture();
        if (was != -1 && was == HitTest(x, y)) Click(was);
        return true;
    }
    case WM_MOUSEWHEEL: {
        float next = std::clamp(scroll - GET_WHEEL_DELTA_WPARAM(w) / float(WHEEL_DELTA) * 60, 0.f, std::max(0.f, extent));
        if (next != scroll) {
            scroll = next;
            Render();
        }
        return true;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) surface.Hide();
        return true;
    case WM_CLOSE:
        surface.Hide();
        return true;
    default:
        return false;
    }
}

}  // namespace otb
