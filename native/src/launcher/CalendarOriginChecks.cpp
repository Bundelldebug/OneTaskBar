#include "launcher/CalendarPanel.h"
#include "dock/TopBar.h"
#include "dock/CompanionCapture.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "core/Log.h"
#include "ui/Style.h"
#include <algorithm>
#include <cmath>

namespace otb {
namespace {
bool Matches(const RECT& a,const RECT& b){
    return std::max({std::abs(a.left-b.left),std::abs(a.top-b.top),
        std::abs(a.right-b.right),std::abs(a.bottom-b.bottom)})<=1;
}
void Advance(){
    MSG msg{};
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(FrameClock::Instance().Active())FrameClock::Instance().Tick();
    Sleep(7);
}
void Settle(){const auto until=GetTickCount64()+520;while(GetTickCount64()<until)Advance();}
}
// Only standalone test windows and isolated preferences are touched. No system cursor/input injection.
bool CalendarPanel::CheckTopOrigin(std::string& report){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) ||
       !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    bool ok=true;
    auto check=[&](bool pass,const char* message){report+=(pass?"PASS ":"FAIL ")+std::string(message)+"\n";ok=ok&&pass;};
    Json before;
    if(!data::Load(L"settings.json",before))return false;
    auto settings=before;
    settings.Set("UIVersion",Json::Of(95.));settings.Set("CompanionTopBar",Json::Of(true));
    settings.Set("Animations",Json::Of(true));data::Save(L"settings.json",settings);style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
    {
        TopBar bar(false);CalendarPanel calendar;int requested=0;
        HWND w=bar.LeftWindow();
        RECT actual{},seen{},start{},half{},returning{},again{},end{};
        auto tap=[&]{
            RECT client{};GetClientRect(w,&client);const auto p=MAKELPARAM(client.right/2,client.bottom/2);
            SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,p);SendMessageW(w,WM_LBUTTONUP,0,p);
        };
        bar.openCalendarFromCapsule=[&](const RECT& capsule){++requested;seen=capsule;calendar.ToggleFromTopCapsule(capsule);};
        GetWindowRect(w,&actual);
        // Displace the actual host as Home does; cached layout slots must not be used.
        SetWindowPos(w,nullptr,actual.left+23,actual.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
        GetWindowRect(w,&actual);
        tap();
        check(requested==1 && Matches(actual,seen),"clock/battery click forwards its moved HWND rectangle in screen pixels");
        check(calendar.Visible() && calendar.VisibleFootprint(start) && (!style::Animations() || Matches(actual,start)),
              "animated calendar starts at all four edges of the actual capsule before first frame");
        if(style::Animations()){
            for(int i=0;i<30;++i){Advance();calendar.VisibleFootprint(half);if(half.bottom-half.top>actual.bottom-actual.top+4)break;}
            check(half.bottom-half.top>start.bottom-start.top+4,"calendar has a genuinely growing intermediate native viewport");
            calendar.ToggleFromTopCapsule(actual);
            calendar.VisibleFootprint(returning);
            check(!calendar.Visible()&&Matches(half,returning),"closing during opening preserves the last drawn frame");
            Advance();
            calendar.VisibleFootprint(returning);calendar.ToggleFromTopCapsule(actual);calendar.VisibleFootprint(again);
            check(calendar.Visible()&&Matches(returning,again),"reopening during return preserves the live physical rectangle");
        }
        Settle();
        calendar.VisibleFootprint(end);
        check(end.bottom-end.top>actual.bottom-actual.top && end.left<seen.right && end.right>seen.left,
              "settled calendar remains aligned with the invoking capsule, not a fixed screen corner");
        RECT crop=end;MapWindowPoints(nullptr,calendar.Handle(),reinterpret_cast<POINT*>(&crop),2);
        check(companion_capture::Save(calendar.Handle(),crop,DataFolder()+L"\\calendar-status-open.png"),
              "capture the settled calendar widget over the probe's own matte");
        SendMessageW(calendar.Handle(),WM_KEYDOWN,VK_ESCAPE,0);Settle();
        check(!IsWindowVisible(calendar.Handle()),"Escape retracts and retires the native calendar window");
        settings.Set("Animations",Json::Of(false));data::Save(L"settings.json",settings);style::Reload();
        tap();RECT instant{};calendar.VisibleFootprint(instant);
        check(calendar.Visible()&&instant.bottom-instant.top>actual.bottom-actual.top+80,
              "reduced motion presents the expanded calendar immediately");
        tap();check(!IsWindowVisible(calendar.Handle()),"reduced motion hides the calendar immediately on second press");
        calendar.HideNow();
    }
    LauncherPanel::KeepOnDeactivate(false);
    check(data::Save(L"settings.json",before),"calendar fixture restores isolated settings");
    style::Reload();
    return ok;
}
}
