#pragma once
#include <windows.h>

#include "launcher/LauncherPanel.h"

namespace otb {
class TopBar;

// The calendar (C# CalendarWindow, non-Dex): a 346 x 370 glass panel left of the panel whose clock opened it (the
// notification centre or quick settings), its tops level: "yyyy년 M월" (19 semibold) with previous / next keys, the
// weekday names and six weeks of days (today on #3478FD, the chosen day on the card face, Sundays red, other months
// faded), and "오늘" at the bottom.
class CalendarPanel : public LauncherPanel {
public:
    CalendarPanel();
    ~CalendarPanel() override;
    std::function<TopBar*()> clockOwner;
    void RetireClock() { if(IsOwnedStatusFace())HideNow(); }
    static bool CheckTopOrigin(std::string& report);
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
    D2D1_SIZE_F Preferred() override { return D2D1::SizeF(346, 370); }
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
    void Move(int months);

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
        bool& current, int& column, D2D1_RECT_F& cell);
    void DrawCalendarGrid(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top, float& right,
        float& left, D2D1_RECT_F& todayKey);
    static void CheckCalendarOrigin(auto& check, auto& settings, auto& bar, auto& calendar, int& requested);
};

}  // namespace otb
