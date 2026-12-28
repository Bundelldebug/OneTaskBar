#pragma once
#include <windows.h>

#include <map>
#include <string>
#include <vector>

#include "launcher/LauncherPanel.h"

namespace otb {
class TopBar;

// The calendar (C# CalendarWindow, non-Dex): a 346 x 414 glass panel left of the panel whose clock opened it (the
// notification centre or quick settings), its tops level: "yyyy년 M월" (19 semibold) with previous / next keys, the
// weekday names and six weeks of days (today on #3478FD, the chosen day on the card face, Sundays red, other months
// faded), what the
// chosen day is and what is due on it, and "오늘" at the bottom.
class CalendarPanel : public LauncherPanel {
public:
    CalendarPanel();
    ~CalendarPanel() override;
    std::function<TopBar*()> clockOwner;
    void RetireClock() { if(IsOwnedStatusFace())HideNow(); }
    static bool CheckTopOrigin(std::string& report);
    // The checks: `day` chosen while it is `now`, with what is due on which day (yyyymmdd).
    void ProbeDay(const SYSTEMTIME& day, const SYSTEMTIME& now, std::map<int, std::vector<std::wstring>> sample) {
        selected = shown = day;
        today = now;
        due = std::move(sample);
        Render();
    }
    // ShellController.ToggleCalendar: opens beside `anchor` (its window), or closes when it is open.
    void ToggleBeside(HWND anchor, bool fromUpperStatus=false);
    // Under the top bar's clock at the left.
    void ToggleTop();
    // The actual physical clock/battery host that received this press, including its live Home displacement.
    void ToggleFromTopCapsule(const RECT& capsule);

private:
    enum Hot : int { kPrevious = 1, kNext, kToday, kFold, kDays = 100 };
    bool OwnsStatusFace()const override { return true; }
    bool TunedPlate(ID2D1DeviceContext*,const D2D1_RECT_F&,float radius)const override;
    bool Blurred()const override;
    float BackdropBlur()const override;
    void PaintBorrowedStatusInk(ID2D1DeviceContext*,const D2D1_RECT_F&,float,float)const override;
    void StatusFaceVisible(const RECT&,const RECT&)override;
    D2D1_COLOR_F clockInk{};

    void Load() override;
    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(346, 414); }
    bool Mirrors() const override { return false; }
    D2D1_POINT_2F Position(float width, float height, float screenWidth, float screenHeight, const D2D1_RECT_F& work) override;
    void Content(ID2D1DeviceContext* context) override;
    D2D1_RECT_F todayCell{};
    bool OrbTarget(D2D1_RECT_F& box, float& corner) const override {
        box = todayCell;
        corner = (box.bottom - box.top) / 2;
        return true;
    }
    void Pressed(int id) override;
    friend struct FeatureChecks;
    void Choose(const SYSTEMTIME& date);
    bool Navigate(WPARAM key, bool control, bool shift);
    void Move(int months, int edge = 0);
    // The date in cell `index` of the 42 shown.
    SYSTEMTIME DateAt(int index) const;
    // The day's public holiday (Holidays.h), or empty. Keep the displayed year and its neighbours.
    const std::wstring& HolidayOn(const SYSTEMTIME& day);
    const std::vector<std::wstring>* DueOn(const SYSTEMTIME& day) const;
    void DrawChosenDay(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft);
    void Context(int id) override;
    // Arrows walk the days, Page Up and Down the months, Home comes back to today.
    bool Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) override;
    void Walk(int days);
    std::map<int, std::map<int, std::wstring>> holidays;
    std::map<int, std::vector<std::wstring>> due;  // the reminders with a date, read when the panel opens

    RECT anchor{};
    bool upperStatusAnchor=false;
    SYSTEMTIME shown{}, selected{}, today{};

    static void CheckAnimatedCalendar(auto& check, auto& calendar, RECT& projected, RECT& projectedSource,
        auto& ownsPixels, RECT& start, RECT& actual, RECT& half, RECT& returning, RECT& again, auto& tapCalendar);
    static void ReadCalendarFrame(HWND& w, RECT& actual, auto& tap);
    static void CheckInstantCalendar(auto& check, auto& calendar, RECT& actual, auto& tapCalendar, RECT& instant);
    static void CaptureSettledCalendar(auto& check, auto& calendar, int& broadcasts, RECT& projected, auto& ownsPixels,
        auto& calendarImage, auto& clockImage, RECT& end, RECT& actual, RECT& crop);
    void DrawCalendarCell(ID2D1DeviceContext*& context, D2D1_COLOR_F& ink, int& day, bool& isToday, bool& chosen,
        bool& current, bool red, bool marked, D2D1_RECT_F& cell);
    void DrawCalendarGrid(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top, float& right,
        float& left, D2D1_RECT_F& todayKey);
    static void CheckCalendarOrigin(auto& check, auto& settings, auto& bar, auto& calendar, int& requested);
};

}  // namespace otb
