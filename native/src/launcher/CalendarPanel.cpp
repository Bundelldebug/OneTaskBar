#include "launcher/CalendarPanel.h"
#include "core/RustFeatures.h"
#include "desktop/Holidays.h"
#include "system/GoogleTasks.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "dock/TopBar.h"
#include "ui/DockLook.h"
#include "ui/Style.h"

#include <algorithm>
#include <string>

#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/TouchInput.h"

namespace otb {

using draw::Label;

namespace {

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

int DaysIn(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : days[month - 1];
}

// Day of the week (0 Sunday) by Zeller's rule (Sakamoto's form).
int Weekday(int year, int month, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 3) year -= 1;
    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

int Key(const SYSTEMTIME& day) { return day.wYear * 10000 + day.wMonth * 100 + day.wDay; }
OtbDay DayOf(const SYSTEMTIME& day) { return {day.wYear, day.wMonth, day.wDay}; }

bool Same(const SYSTEMTIME& a, int year, int month, int day) { return a.wYear == year && a.wMonth == month && a.wDay == day; }

}  // namespace

CalendarPanel::CalendarPanel() : LauncherPanel(L"One TaskBar · calendar", 30, Style::Rise) {}

CalendarPanel::~CalendarPanel(){RetireClock();}

bool CalendarPanel::TunedPlate(ID2D1DeviceContext* c,const D2D1_RECT_F& box,float r)const{
    if(!IsOwnedStatusFace())return false;
    material::DockPlate(c,box,r);
    return true;
}
bool CalendarPanel::Blurred()const{return !IsOwnedStatusFace() || dock_look::Blurred();}
float CalendarPanel::BackdropBlur()const{return IsOwnedStatusFace()?dock_look::Blur():-1.f;}
void CalendarPanel::PaintBorrowedStatusInk(ID2D1DeviceContext* c,const D2D1_RECT_F& box,float compact,float alpha)const{
    auto* source=clockOwner?clockOwner():nullptr;
    if(!source)return;
    D2D1_MATRIX_3X2_F saved;c->GetTransform(&saved);
    c->SetTransform(D2D1::Matrix3x2F::Translation((box.left+box.right-compact)*.5f,box.top)*saved);
    auto layer=D2D1::LayerParameters1();layer.opacity=alpha;
    if(alpha<.999f)c->PushLayer(layer,nullptr);
    source->PaintCalendarSource(c,compact);
    if(alpha<.999f)c->PopLayer();
    c->SetTransform(saved);
}
void CalendarPanel::StatusFaceVisible(const RECT& source,const RECT& drawn){
    if(auto* bar=clockOwner?clockOwner():nullptr){
        bar->SetCalendarSourceHidden(!IsRectEmpty(&drawn));
        if(bar->calendarFootprintChanged)bar->calendarFootprintChanged(source,drawn);
    }
}

void CalendarPanel::ToggleBeside(HWND window, bool fromUpperStatus) {
    if (Visible()) {
        Close();
        return;
    }
    anchor = RECT{};
    if (window) GetWindowRect(window, &anchor);
    upperStatusAnchor=fromUpperStatus&&!IsRectEmpty(&anchor);
    FromTop(upperStatusAnchor?3:0); // A recent companion launch must not become a lower dock / panel launch origin.
    Open();
}

void CalendarPanel::ToggleTop() {
    if (Visible()) {
        Close();
        return;
    }
    anchor = RECT{};
    upperStatusAnchor=false;
    FromTop(1);
    Open();
}

void CalendarPanel::ToggleFromTopCapsule(const RECT& capsule) {
    if (Visible()) {
        Close();
        return;
    }
    if (IsRectEmpty(&capsule)) {
        ToggleTop();
        return;
    }
    anchor = {};
    upperStatusAnchor=false;
    auto* owner=clockOwner?clockOwner():nullptr;
    clockInk=owner?owner->CalendarSourceInk():dock_look::Ink(dock_look::DefaultDarkInk());
    FromStatusCapsule(capsule);
    Open();
}

void CalendarPanel::Load() {
    surface.SetDockGlass(IsOwnedStatusFace());
    GetLocalTime(&today);
    shown = selected = today;
    due.clear();
    for (const auto& reminder : google_tasks::List()) {
        int year = 0, month = 0, day = 0;
        if (swscanf(reminder.dueIso.c_str(), L"%4d-%2d-%2d", &year, &month, &day) == 3) due[year * 10000 + month * 100 + day].push_back(reminder.title);
    }
}

SYSTEMTIME CalendarPanel::DateAt(int index) const {
    int year = shown.wYear, month = shown.wMonth, day = index - Weekday(year, month, 1) + 1;
    if (day < 1) {
        if (--month == 0) month = 12, --year;
        day += DaysIn(year, month);
    } else if (day > DaysIn(year, month)) {
        day -= DaysIn(year, month);
        if (++month > 12) month = 1, ++year;
    }
    return SYSTEMTIME{WORD(year), WORD(month), WORD(Weekday(year, month, day)), WORD(day)};
}

const std::wstring& CalendarPanel::HolidayOn(const SYSTEMTIME& day) {
    static const std::wstring none;
    auto year = holidays.find(day.wYear);
    if (year == holidays.end()) {
        for (auto it = holidays.begin(); it != holidays.end();) {
            if (it->first < shown.wYear - 1 || it->first > shown.wYear + 1)
                it = holidays.erase(it);
            else
                ++it;
        }
    }
    if (year == holidays.end()) year = holidays.emplace(day.wYear, HolidaysFor(day.wYear)).first;
    const auto found = year->second.find(Key(day));
    return found == year->second.end() ? none : found->second;
}

const std::vector<std::wstring>* CalendarPanel::DueOn(const SYSTEMTIME& day) const {
    const auto found = due.find(Key(day));
    return found == due.end() ? nullptr : &found->second;
}

void CalendarPanel::Context(int id) {
    if (id < kDays || id >= kDays + 42) return;
    enum { kRemind = 1, kCopy };
    const SYSTEMTIME day = DateAt(id - kDays);
    POINT at;
    input::PointerPosition(&at);
    const int choice = glass_menu::Run({{kRemind, L"이 날에 리마인더 추가", "notification"}, {kCopy, L"날짜 복사", "clipboard"}}, at);
    if (choice == kCopy) {
        shell::CopyText(loc::Date(day, L"yyyy년 M월 d일 dddd"));
        Close();
    } else if (choice == kRemind) {
        wchar_t iso[16];
        swprintf(iso, 16, L"%04d-%02d-%02d", day.wYear, day.wMonth, day.wDay);
        HideNow();
        google_tasks::PromptAdd(nullptr, iso);
    }
}

void CalendarPanel::Choose(const SYSTEMTIME& date) {
    if (date.wYear < 1900 || date.wYear > 2119 || Key(date) == Key(selected)) return;
    shown = selected = date;
    ResetPresses();
    Render();
}

void CalendarPanel::Walk(int days) {
    const OtbDay to = otb_day_walk(DayOf(selected), days);
    Choose(SYSTEMTIME{WORD(to.year), WORD(to.month), WORD(Weekday(to.year, to.month, to.day)), WORD(to.day)});
}

bool CalendarPanel::Extra(UINT message, WPARAM w, LPARAM, LRESULT&) {
    if (message != WM_KEYDOWN) return false;
    return Navigate(w, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0);
}

bool CalendarPanel::Navigate(WPARAM w, bool control, bool shift) {
    if (control && (w == VK_LEFT || w == VK_RIGHT)) {
        auto it = due.upper_bound(Key(selected));
        if (w == VK_LEFT) {
            it = due.lower_bound(Key(selected));
            if (it == due.begin()) return true;
            --it;
        }
        if (it != due.end()) {
            const int year = it->first / 10000, month = it->first / 100 % 100, day = it->first % 100;
            if (month >= 1 && month <= 12 && day >= 1 && day <= DaysIn(year, month))
                Choose(SYSTEMTIME{WORD(year), WORD(month), WORD(Weekday(year, month, day)), WORD(day)});
        }
        return true;
    }
    switch (w) {
    case VK_LEFT: Walk(-1); return true;
    case VK_RIGHT: Walk(1); return true;
    case VK_UP: Walk(-7); return true;
    case VK_DOWN: Walk(7); return true;
    case VK_PRIOR:
    case VK_NEXT:
        Move((w == VK_PRIOR ? -1 : 1) * (control ? 12 : 1));
        return true;
    case VK_HOME:
    case VK_END:
        if (control) {
            Move(0, w == VK_HOME ? -1 : 1);
        } else if (shift || w == VK_END) {
            const auto to = otb_day_week_edge(DayOf(selected), w == VK_END);
            Choose(SYSTEMTIME{WORD(to.year), WORD(to.month), WORD(Weekday(to.year, to.month, to.day)), WORD(to.day)});
        } else {
            Pressed(kToday);
        }
        return true;
    default: return false;
    }
}

D2D1_POINT_2F CalendarPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    // ToggleCalendar: 12 left of the panel that opened it with the same top; right of it when there is no room; inside
    // the work area by 8.
    HMONITOR monitor = style::DockMonitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float scale = surface.Scale();
    bool known = anchor.right > anchor.left;
    float left = known ? (anchor.left - info.rcMonitor.left) / scale : work.right, right = known ? (anchor.right - info.rcMonitor.left) / scale : work.right;
    float top = known ? (anchor.top - info.rcMonitor.top) / scale : work.bottom - h;
    if(known&&upperStatusAnchor){
        const float below=(anchor.bottom-info.rcMonitor.top)/scale+8;
        return D2D1::Point2F(std::clamp(right-w,work.left,std::max(work.left,work.right-w)),
                             std::clamp(below,work.top,std::max(work.top,work.bottom-h)));
    }
    float x = left - w - 12, y = top;
    // above the dock, status bar or panel it came from, right edges lined up; beside it when there is no room.
    float above = top - h - 12;
    if (known && above >= work.top + 8) {
        x = right - w;
        y = above;
    } else if (x < work.left) {
        x = right + 12;
    }
    x = std::max(work.left, std::min(work.right - w, x));
    y = std::max(work.top, std::min(work.bottom - h, y));
    return D2D1::Point2F(x, y);
}

void CalendarPanel::Move(int months, int edge) {
    const auto to = otb_day_page(DayOf(selected), months, edge);
    Choose(SYSTEMTIME{WORD(to.year), WORD(to.month), WORD(Weekday(to.year, to.month, to.day)), WORD(to.day)});
}

void CalendarPanel::DrawCalendarCell(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, int& day, bool& isToday, bool& chosen,
    bool& current, bool red, bool marked, D2D1_RECT_F& cell) {
    // the today and chosen marks are true circles, not ovals.
    float r = std::min(18.f, std::min(cell.right - cell.left, cell.bottom - cell.top) / 2);
    float cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
    D2D1_RECT_F round = D2D1::RectF(cx - r, cy - r, cx + r, cy + r);
    if (isToday) {
        Com<ID2D1SolidColorBrush> accent;
        context->CreateSolidColorBrush(Argb(0xFF, 0x34, 0x78, 0xFD), accent.Put());
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), accent.Get());
    } else if (chosen) {
        material::Card(context, round, r);
    }
    D2D1_COLOR_F color = isToday ? Argb(0xFF, 0xF4, 0xF8, 0xF5) : red ? Argb(0xFF, 0xE6, 0x6B, 0x71) : ink;
    if (!current) color.a *= .35f;
    Label(context, std::to_wstring(day), 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, cell, color, false);
    if (!marked) return;
    // Something is due that day.
    Com<ID2D1SolidColorBrush> dot;
    D2D1_COLOR_F mark = isToday ? color : Argb(0xFF, 0x5C, 0x96, 0xFF);
    if (!current) mark.a *= .45f;
    context->CreateSolidColorBrush(mark, dot.Put());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + r - 5), 2, 2), dot.Get());
}

// "크리스마스 · 7일 후" and, under it, what is due.
void CalendarPanel::DrawChosenDay(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft) {
    const std::wstring& holiday = HolidayOn(selected);
    const std::wstring name = holiday.empty() ? loc::Date(selected, L"M월 d일 dddd") : loc::Date(selected, L"M월 d일") + L" " + loc::T(holiday.substr(0, holiday.find(L" · ")));
    const float middle = (box.top + box.bottom) / 2;
    const auto* things = DueOn(selected);
    const auto first = things ? D2D1::RectF(box.left, box.top, box.right, middle) : box;
    draw::VerbatimLabel(context, name + L"  ·  " + rust::Take(otb_day_summary(DayOf(selected), DayOf(today), rust::Lang())), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, first, ink);
    if (!things) return;
    Com<ID2D1SolidColorBrush> dot;
    context->CreateSolidColorBrush(Argb(0xFF, 0x5C, 0x96, 0xFF), dot.Put());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(box.left + 3, (middle + box.bottom) / 2), 2.5f, 2.5f), dot.Get());
    const std::wstring more = things->size() > 1 ? L"+" + std::to_wstring(things->size() - 1) : L"";
    const float tail = more.empty() ? 0 : 28;
    draw::VerbatimLabel(context, things->front(), 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.left + 12, middle, box.right - tail, box.bottom), soft);
    draw::VerbatimLabel(context, more, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(box.right - tail, middle, box.right, box.bottom), soft);
}

void CalendarPanel::DrawCalendarGrid(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top,
    float& right, float& left, D2D1_RECT_F& todayKey) {
    // Seven rows of seven: the names (12, muted), then the days (13; buttons 2 apart, radius 18).
    float gridTop = top + 54, gridBottom = todayKey.top - 54, cellW = (right - left) / 7, cellH = (gridBottom - gridTop) / 7;
    const wchar_t* names[] = {L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
    for (int c = 0; c < 7; ++c)
        Label(context, names[c], 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left + c * cellW, gridTop, left + (c + 1) * cellW, gridTop + cellH), soft, false);
    todayCell = D2D1_RECT_F{};
    for (int i = 0; i < 42; ++i) {
        const SYSTEMTIME date = DateAt(i);
        int year = date.wYear, month = date.wMonth, day = date.wDay;
        bool current = month == shown.wMonth, isToday = Same(today, year, month, day), chosen = Same(selected, year, month, day);
        int column = i % 7, row = i / 7 + 1;
        D2D1_RECT_F cell = D2D1::RectF(left + column * cellW + 2, gridTop + row * cellH + 2, left + (column + 1) * cellW - 2, gridTop + (row + 1) * cellH - 2);
        if (isToday) {
            float r = std::min(18.f, std::min(cell.right - cell.left, cell.bottom - cell.top) / 2), cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
            todayCell = D2D1::RectF(cx - r, cy - r, cx + r, cy + r);
        }
        const bool red = column == 0 || !HolidayOn(date).empty(), marked = DueOn(date) != nullptr;
        Press(context, kDays + i, cell, [&] {
            DrawCalendarCell(context, ink, day, isToday, chosen, current, red, marked, cell);
        });
    }
}

void CalendarPanel::Content(ID2D1DeviceContext* context) {
    const bool clock=IsOwnedStatusFace();
    D2D1_COLOR_F ink=clock?clockInk:material::Text(),soft=clock?clockInk:material::Muted();
    if(clock)soft.a*=.72f;
    float left = 18, right = width - 18, top = 18, bottom = height - 18;
    // The header (44, 10 under it): "yyyy년 M월" and the keys (32, glyphs 17).
    SYSTEMTIME first = shown;
    first.wDay = 1;
    const std::wstring title = loc::Date(first, L"yyyy년 M월");
    const float nav=right-(clock?36.f:0.f);
    D2D1_RECT_F previous=D2D1::RectF(nav-64,top+6,nav-32,top+38), next=D2D1::RectF(nav-32,top+6,nav,top+38);
    RevealRow(context, 0, [&] {
    Label(context, title, 19, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, top, nav - 70, top + 44), ink, false);
    if(clock){
        const auto fold=D2D1::RectF(right-32,top+6,right,top+38);
        Press(context,kFold,fold,[&]{glyphs::Draw(context,"close",ink,{right-16,top+22},14);});
    }
    Press(context, kPrevious, previous, [&] { glyphs::Draw(context, "back", ink, D2D1::Point2F(previous.left + 16, previous.top + 16), 17); });
    Press(context, kNext, next, [&] { glyphs::Draw(context, "chevron", ink, D2D1::Point2F(next.left + 16, next.top + 16), 17); });
    });
    // "오늘" (34 high, 10 above it) at the bottom.
    D2D1_RECT_F todayKey = D2D1::RectF(left, bottom - 34, right, bottom);
    RevealRow(context, 1, [&] {
    Press(context, kToday, todayKey, [&] {
        material::Card(context, todayKey, 17);
        Label(context, L"오늘", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, todayKey, ink, false);
    }, 17);
    });
    RevealRow(context, 2, [&] {
        DrawChosenDay(context, D2D1::RectF(left + 6, todayKey.top - 48, right - 6, todayKey.top - 8), ink, soft);
        DrawCalendarGrid(context, soft, ink, top, right, left, todayKey);
    });
}

void CalendarPanel::Pressed(int id) {
    if(id==kFold){Close();return;}
    if (id == kPrevious) {
        Move(-1);
    } else if (id == kNext) {
        Move(1);
    } else if (id == kToday) {
        GetLocalTime(&today);
        shown = selected = today;
        ResetPresses();
        Render();
    } else if (id >= kDays && id < kDays + 42) {
        Choose(DateAt(id - kDays));
    }
}

}  // namespace otb
