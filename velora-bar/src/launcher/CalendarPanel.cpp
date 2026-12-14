#include "launcher/CalendarPanel.h"
#include "ui/Loc.h"
#include "dock/TopBar.h"
#include "ui/DockLook.h"
#include "ui/Style.h"

#include <algorithm>
#include <string>

#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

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

void CalendarPanel::Move(int months) {
    // MoveMonth: the 1st of the month before or after.
    int month = shown.wMonth - 1 + months, year = shown.wYear + (month < 0 ? -1 : month / 12);
    month = (month % 12 + 12) % 12;
    shown.wYear = WORD(year);
    shown.wMonth = WORD(month + 1);
    shown.wDay = 1;
    ResetPresses();
    Render();
}

void CalendarPanel::DrawCalendarCell(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, int& day, bool& isToday, bool& chosen,
    bool& current, int& column, D2D1_RECT_F& cell) {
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
    D2D1_COLOR_F color = isToday ? Argb(0xFF, 0xF4, 0xF8, 0xF5) : column == 0 ? Argb(0xFF, 0xE6, 0x6B, 0x71) : ink;
    if (!current) color.a *= .35f;
    Label(context, std::to_wstring(day), 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, cell, color, false);
}

void CalendarPanel::DrawCalendarGrid(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top,
    float& right, float& left, D2D1_RECT_F& todayKey) {
    // Seven rows of seven: the names (12, muted), then the days (13; buttons 2 apart, radius 18).
    float gridTop = top + 54, gridBottom = todayKey.top - 10, cellW = (right - left) / 7, cellH = (gridBottom - gridTop) / 7;
    const wchar_t* names[] = {L"일", L"월", L"화", L"수", L"목", L"금", L"토"};
    for (int c = 0; c < 7; ++c)
        Label(context, names[c], 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left + c * cellW, gridTop, left + (c + 1) * cellW, gridTop + cellH), soft, false);
    int lead = Weekday(shown.wYear, shown.wMonth, 1);
    int prevMonth = shown.wMonth == 1 ? 12 : shown.wMonth - 1, prevYear = shown.wMonth == 1 ? shown.wYear - 1 : shown.wYear;
    int nextMonth = shown.wMonth == 12 ? 1 : shown.wMonth + 1, nextYear = shown.wMonth == 12 ? shown.wYear + 1 : shown.wYear;
    int count = DaysIn(shown.wYear, shown.wMonth), before = DaysIn(prevYear, prevMonth);
    todayCell = D2D1_RECT_F{};
    for (int i = 0; i < 42; ++i) {
        int year = shown.wYear, month = shown.wMonth, day = i - lead + 1;
        if (day < 1) {
            year = prevYear;
            month = prevMonth;
            day += before;
        } else if (day > count) {
            year = nextYear;
            month = nextMonth;
            day -= count;
        }
        bool current = month == shown.wMonth, isToday = Same(today, year, month, day), chosen = Same(selected, year, month, day);
        int column = i % 7, row = i / 7 + 1;
        D2D1_RECT_F cell = D2D1::RectF(left + column * cellW + 2, gridTop + row * cellH + 2, left + (column + 1) * cellW - 2, gridTop + (row + 1) * cellH - 2);
        if (isToday) {
            float r = std::min(18.f, std::min(cell.right - cell.left, cell.bottom - cell.top) / 2), cx = (cell.left + cell.right) / 2, cy = (cell.top + cell.bottom) / 2;
            todayCell = D2D1::RectF(cx - r, cy - r, cx + r, cy + r);
        }
        Press(context, kDays + i, cell, [&] {
            DrawCalendarCell(context, ink, day, isToday, chosen, current, column, cell);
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
        // A day is chosen and its month shows.
        int i = id - kDays, lead = Weekday(shown.wYear, shown.wMonth, 1), day = i - lead + 1, count = DaysIn(shown.wYear, shown.wMonth);
        SYSTEMTIME pick = shown;
        if (day < 1) {
            Move(-1);
            pick = shown;
            pick.wDay = WORD(day + DaysIn(pick.wYear, pick.wMonth));
        } else if (day > count) {
            Move(1);
            pick = shown;
            pick.wDay = WORD(day - count);
        } else {
            pick.wDay = WORD(day);
        }
        selected = pick;
        shown.wDay = pick.wDay;
        ResetPresses();
        Render();
    }
}

}  // namespace otb
