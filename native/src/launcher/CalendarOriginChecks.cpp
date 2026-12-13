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
// Read from the same composited image we save as evidence. GetPixel on the display DC
// can omit a DirectComposition overlay even when CAPTUREBLT records the actual surface.
COLORREF SamplePlate(const std::wstring& file){
    auto* wic=Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;Com<IWICBitmapFrameDecode> frame;Com<IWICFormatConverter> image;
    UINT w=0,h=0;
    if(FAILED(wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.Put())) ||
       FAILED(decoder->GetFrame(0,frame.Put())) || FAILED(frame->GetSize(&w,&h)) || !w || h<=5 ||
       FAILED(wic->CreateFormatConverter(image.Put())) ||
       FAILED(image->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return CLR_INVALID;
    WICRect point{int(w/2),5,1,1};BYTE pixel[4]{};
    return SUCCEEDED(image->CopyPixels(&point,4,sizeof(pixel),pixel))?RGB(pixel[2],pixel[1],pixel[0]):CLR_INVALID;
}
void Advance(){
    MSG msg{};
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(FrameClock::Instance().Active())FrameClock::Instance().Tick();
    Sleep(7);
}
void Settle(){const auto until=GetTickCount64()+520;while(GetTickCount64()<until)Advance();}
}
void CalendarPanel::CheckAnimatedCalendar(auto& check, auto& calendar, RECT& projected, RECT& projectedSource,
    auto& ownsPixels, RECT& start, RECT& actual, RECT& half, RECT& returning, RECT& again, auto& tapCalendar) {
    check(calendar.Visible() && calendar.VisibleFootprint(start) && (!style::Animations() || Matches(actual,start)),
          "animated calendar starts at all four edges of the actual capsule before first frame");
    check(ownsPixels() && Matches(projected, start) && Matches(projectedSource,actual),
          "calendar is sole input/drawing owner at first presentation and publishes its first footprint");
    if(style::Animations()){
        for(int i=0;i<30;++i){Advance();calendar.VisibleFootprint(half);if(half.bottom-half.top>actual.bottom-actual.top+4)break;}
        check(half.bottom-half.top>start.bottom-start.top+4,"calendar has a genuinely growing intermediate native viewport");
        check(ownsPixels() && half.top==actual.top && Matches(projected,half),
              "growing clock stays on its own top seam and publishes its current width to siblings");
        RECT partial=half;MapWindowPoints(nullptr,calendar.Handle(),reinterpret_cast<POINT*>(&partial),2);
        check(companion_capture::Save(calendar.Handle(),partial,DataFolder()+L"\\calendar-status-growing.png"),
              "capture the single replacement surface during growth");
        const POINT capMid{(actual.left+actual.right)/2,(actual.top+actual.bottom)/2};
        tapCalendar(capMid);
        calendar.VisibleFootprint(returning);
        check(!calendar.Visible()&&Matches(half,returning),"closing during opening preserves the last drawn frame");
        Advance();
        calendar.VisibleFootprint(returning);tapCalendar(capMid);calendar.VisibleFootprint(again);
        check(calendar.Visible()&&Matches(returning,again),"reopening during return preserves the live physical rectangle");
    }
    Settle();
}

void CalendarPanel::ReadCalendarFrame(HWND& w, RECT& actual, auto& tap) {
    GetWindowRect(w,&actual);
    // Displace the actual host as Home does; cached layout slots must not be used.
    SetWindowPos(w,nullptr,actual.left+23,actual.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    GetWindowRect(w,&actual);
    tap();
}

void CalendarPanel::CheckInstantCalendar(auto& check, auto& calendar, RECT& actual, auto& tapCalendar, RECT& instant) {
    check(calendar.Visible()&&instant.bottom-instant.top>actual.bottom-actual.top+80,
          "reduced motion presents the expanded calendar immediately");
    const float dpi=GetDpiForWindow(calendar.Handle())/96.f;
    tapCalendar({instant.right-LONG(std::lround(34*dpi)),instant.top+LONG(std::lround(40*dpi))});
    check(!IsWindowVisible(calendar.Handle()),"the replacement's own close control returns to the clock immediately in reduced motion");
}

void CalendarPanel::CaptureSettledCalendar(auto& check, auto& calendar, int& broadcasts, RECT& projected, auto& ownsPixels,
    auto& calendarImage, auto& clockImage, RECT& end, RECT& actual, RECT& crop) {
    check(companion_capture::Save(calendar.Handle(),crop,calendarImage),
          "capture the settled calendar widget over the probe's own matte");
    check(end.top==actual.top && ownsPixels() && broadcasts>=2 && Matches(projected,end),
          "settled calendar replaces the clock completely instead of opening beneath an intact capsule");
    check(SamplePlate(clockImage)==RGB(0x67,0x78,0x90) && SamplePlate(calendarImage)==RGB(0x67,0x78,0x90),
          "actual opened calendar pixels retain the invoking clock's custom dock color");
}

void CalendarPanel::CheckCalendarOrigin(auto& check, auto& settings, auto& bar, auto& calendar, int& requested) {
    int broadcasts=0;RECT projected{},projectedSource{};
    bar.calendarFootprintChanged=[&](const RECT& s,const RECT& p){++broadcasts;projectedSource=s;projected=p;};
    HWND w=bar.LeftWindow();
    auto ownsPixels=[&]{HRGN r=CreateRectRgn(0,0,0,0);const int kind=GetWindowRgn(w,r);DeleteObject(r);
        return bar.CalendarSourceHidden() && kind==NULLREGION;};
    RECT chip{};GetClientRect(w,&chip);
    const auto clockImage=DataFolder()+L"\\calendar-status-clock.png", calendarImage=DataFolder()+L"\\calendar-status-open.png";
    check(companion_capture::Save(w,chip,clockImage),
          "capture the real clock and its customized dock material");
    RECT actual{},seen{},start{},half{},returning{},again{},end{};
    auto tap=[&]{
        RECT client{};GetClientRect(w,&client);const auto p=MAKELPARAM(client.right/2,client.bottom/2);
        SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,p);SendMessageW(w,WM_LBUTTONUP,0,p);
    };
    auto tapCalendar=[&](POINT at){
        ScreenToClient(calendar.Handle(),&at);const auto p=MAKELPARAM(at.x,at.y);
        SendMessageW(calendar.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,p);SendMessageW(calendar.Handle(),WM_LBUTTONUP,0,p);
    };
    bar.openCalendarFromCapsule=[&](const RECT& capsule){++requested;seen=capsule;calendar.ToggleFromTopCapsule(capsule);};
    ReadCalendarFrame(w, actual, tap);
    check(requested==1 && Matches(actual,seen),"clock/battery click forwards its moved HWND rectangle in screen pixels");
    CheckAnimatedCalendar(check, calendar, projected, projectedSource, ownsPixels, start, actual, half, returning, again, tapCalendar);
    calendar.VisibleFootprint(end);
    check(end.bottom-end.top>actual.bottom-actual.top && end.left<seen.right && end.right>seen.left,
          "settled calendar remains aligned with the invoking capsule, not a fixed screen corner");
    RECT crop=end;MapWindowPoints(nullptr,calendar.Handle(),reinterpret_cast<POINT*>(&crop),2);
    CaptureSettledCalendar(check, calendar, broadcasts, projected, ownsPixels, calendarImage, clockImage, end, actual, crop);
    SendMessageW(calendar.Handle(),WM_KEYDOWN,VK_ESCAPE,0);Settle();
    check(!IsWindowVisible(calendar.Handle()),"Escape retracts and retires the native calendar window");
    check(!bar.CalendarSourceHidden() && IsRectEmpty(&projected),
          "return restores original clock ownership and releases sibling displacement");
    settings.Set("Animations",Json::Of(false));data::Save(L"settings.json",settings);style::Reload();
    tap();RECT instant{};calendar.VisibleFootprint(instant);
    CheckInstantCalendar(check, calendar, actual, tapCalendar, instant);
    tap();calendar.HideNow();check(!bar.CalendarSourceHidden() && IsRectEmpty(&projected),
        "immediate hide cannot strand an invisible clock or stale sibling reservation");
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
    settings.Set("DockBackgroundKind",Json::Of(1.));
    settings.Set("DockBackgroundColor",Json::Of(std::wstring(L"#677890")));
    settings.Set("Animations",Json::Of(true));data::Save(L"settings.json",settings);style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
    {
        TopBar bar(false);CalendarPanel calendar;int requested=0;
        calendar.clockOwner=[&bar]{return &bar;};
        CheckCalendarOrigin(check, settings, bar, calendar, requested);
    }
    LauncherPanel::KeepOnDeactivate(false);
    check(data::Save(L"settings.json",before),"calendar fixture restores isolated settings");
    style::Reload();
    return ok;
}
}
