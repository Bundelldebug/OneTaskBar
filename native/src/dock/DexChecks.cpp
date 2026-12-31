#include "dock/Dock.h"
#include "dock/DexLayout.h"
#include "dock/TopBar.h"
#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "shell/Pins.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include "PanelProbe.h"
#include "gfx/ProbeScreen.h"
#include <cmath>
#include <dwmapi.h>
#include <filesystem>
#include <fstream>

namespace otb {
namespace {
// Keep non-opaque pixels over an owned matte, never the user's desktop or another app.
bool CaptureOwned(HWND window,const std::wstring& file) {
    RECT old{};DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    if(pid!=GetCurrentProcessId()||!GetWindowRect(window,&old))return false;
    MONITORINFO mi{sizeof(mi)};if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi))return false;
    LONG w=old.right-old.left,h=old.bottom-old.top,x=mi.rcMonitor.left+(mi.rcMonitor.right-mi.rcMonitor.left-w)/2,y=mi.rcWork.top+100;
    Surface matte(L"One TaskBar - isolated DeX surface",true);matte.Place(x,y-12,w,h+24);
    matte.Draw([](auto* c){c->Clear(D2D1::ColorF(0x405768));});matte.Show();
    if(!SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE))return false;
    // Submit the owned color through the compositor queue before inspecting its pixels.
    const auto deadline=GetTickCount64()+185;
    do{
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            if(m.message==WM_TIMER)continue;
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        DwmFlush();Sleep(7);
    }while(GetTickCount64()<deadline);
    HDC dc=probe_screen::Read();
    bool own=dc!=nullptr;
    if(dc){
        for(int i:{1,2,3}) for(int j:{-5,int(h)+5})
            own=own&&GetPixel(dc,x+(w*i)/4,y+j)==RGB(0x40,0x57,0x68);
        ReleaseDC(nullptr,dc);
    }
    const bool ok=own&&SaveProbeWindow(window,file);
    SetWindowPos(window,HWND_TOPMOST,old.left,old.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE);return ok;
}
}
void Dock::CheckOverflowGeometry(auto& record, auto& dock) {
    const auto more=dock.MoreKey();
    RECT dexScreen{};
    GetWindowRect(dock.apps.Handle(),&dexScreen);
    const int moreHit=dock.HitItem(int((more.left+more.right)/2-dexScreen.left));
    const LONG navStart=dexScreen.left+LONG(std::floor(dock.dexRow.navLeft*dock.apps.Scale()));
    record(L"Three slots show two apps and a real More button, all remaining apps accessible",
        dock.items.size()==2&&!dock.hidden.empty()&&dock.items.size()+dock.hidden.size()==dock.all.size()&&dock.OverflowEntries().size()==dock.hidden.size()&&moreHit==kMoreSlot&&more.right<=navStart);
    Json overflowGeometry=Json::Object();
    overflowGeometry.Set("visibleApps",Json::Of(double(dock.items.size())));
    overflowGeometry.Set("hiddenApps",Json::Of(double(dock.hidden.size())));
    overflowGeometry.Set("moreHit",Json::Of(double(moreHit)));
    overflowGeometry.Set("expectedHit",Json::Of(double(kMoreSlot)));
    overflowGeometry.Set("moreRightPx",Json::Of(double(more.right)));
    overflowGeometry.Set("navigationBeginsPx",Json::Of(double(navStart)));
    overflowGeometry.Set("actualScale",Json::Of(double(dock.apps.Scale())));
    std::ofstream(std::filesystem::path(DataFolder())/L"dex-overflow-geometry.json",std::ios::binary)<<overflowGeometry.Serialize();
}

void Dock::PopulateDexPins(auto& dock) {
    // Populate only the fixture, without launching apps or persisting pins.
    dock.all.clear();
    for (int i = 0; i < 4; ++i) {
        Pin pin;
        pin.key = L"dex-fixture-" + std::to_wstring(i);
        pin.name = L"Reference app";
        pin.target = L"C:\\Windows\\explorer.exe";
        dock.all.push_back(Item{pin, {}, true});
    }
    dock.Layout();
    dock.DrawApps();
}

bool Dock::CheckWorkAreaRestored(auto& original, bool& passed, auto& checks, auto& record, HWND& active, RECT& workBefore) {
    RECT workAfter{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workAfter, 0);
    const HWND after=GetForegroundWindow();
    DWORD focusedPid=0;
    if(after)GetWindowThreadProcessId(after,&focusedPid);
    record(L"Probe does not activate test windows or change the work area",
           (after==active||focusedPid!=GetCurrentProcessId())&&EqualRect(&workBefore,&workAfter));
    record(L"Copied preferences restored", data::Save(L"settings.json", original));
    style::Reload();
    Json report = Json::Object();
    report.Set("passed", Json::Of(passed));
    report.Set("checks", std::move(checks));
    report.Set("scope", Json::Of(std::wstring(L"Reference dimensions, actual owned DeX surfaces and hit areas; no app launch or global keyboard/mouse input")));
    std::ofstream(std::filesystem::path(DataFolder()) / L"dex.json", std::ios::binary) << report.Serialize();
    return passed;
}

void Dock::CheckPlannedRow(auto& record, auto& closeTo) {
    const auto planned=dex::Resolve(1920,4,4,0,false);
    record(L"DeX 1920 DIP: four app slots centered with 15 DIP clear between 28 DIP icons",
        closeTo((planned.left+planned.right)/2,960) && planned.visible==4&&!planned.more && closeTo(dex::Pitch-28,15));
    bool fits=true;
    for(float dpi:{1.f,1.25f,1.5f,2.f})for(float zoom:{.8f,1.f,1.4f})for(float pixels:{900.f,1280.f,1920.f,2560.f,3840.f}){
        float sw=pixels/(dpi*zoom);for(size_t n:{size_t(0),size_t(4),size_t(23),size_t(75)})for(bool left:{false,true}){
            const auto row=dex::Resolve(sw,n,n/2,116/zoom,left);fits&=row.left>=0 && row.right<=row.navLeft+.01f &&
                row.start>=row.pill && row.grid>row.start && row.visible<=n && row.more==(row.visible<n);
        }
    }
    record(L"Measured reservations remain disjoint over 480 width/DPI/zoom/alignment/count combinations",fits);
}

void Dock::CheckDexHits(auto& record, auto& closeTo, auto& dock) {
    record(L"Pinned-only DeX apps are 43 DIP center to center without a separator", closeTo(dock.groupGap, 0) && closeTo(dock.ItemX(1) - dock.ItemX(0), 43));
    record(L"Finder and app grid have distinct hit areas", dock.HitDex(dock.dexLeft + 60) == kSearchSlot &&
        dock.HitDex(dock.dexLeft + dock.dexRow.grid + 17) == kDexAppsSlot && dock.HitDex(dock.ItemX(0) + 19) == -1);
    float back = dock.appsWidth - dex::NavEnd - dex::NavKey / 2;
    record(L"Three separate navigation targets", dock.HitDex(back) == kDexBackSlot &&
        dock.HitDex(back - dex::NavKey) == kDexShowSlot && dock.HitDex(back - 2 * dex::NavKey) == kDesktopsSlot);
    dock.all.back().pinned = false;
    dock.Layout();
    record(L"Running group hit geometry includes the separator", closeTo(dock.groupGap, 20) && closeTo(dock.ItemX(3) - dock.ItemX(2), dex::Pitch+dex::GroupGap));
    dock.DrawApps();
}

void Dock::CheckDexPosition(auto& record, auto& dock, RECT& bounds, float& scale) {
    if(dock.overflow)dock.overflow->Close();
    auto pos=dock.AppColumn(dock.ItemX(1),dock.pitch);
    auto drop=dock.DropAt({pos.right-3,(pos.top+pos.bottom)/2});
    auto nav=dock.DropAt({bounds.right-LONG(20*scale),(bounds.top+bounds.bottom)/2});
    record(L"Reorder uses painted slot centers, excludes navigation and does not change user pins",
        drop.inside&&drop.after&&drop.target==dock.items[1].pin.key&&!nav.inside);
    dock.lowerLaneChanged=nullptr;
}

void Dock::CheckLowerBounds(auto& record, auto& closeTo, auto& dock, RECT& bounds, float& scale, bool& saved,
    MONITORINFO& where) {
    record(L"Companion selects only the identical full-width lower renderer; upper remains its 48-DIP shell",
        saved && !style::dexStyle&&style::DexLowerBar()&&style::companionBar&&TopBar::Height()==48 &&
        bounds.left==where.rcMonitor.left&&bounds.right==where.rcMonitor.right&&closeTo((bounds.bottom-bounds.top)/scale,42) &&
        !dock.start.Visible()&&closeTo(dock.ItemX(1)-dock.ItemX(0),43));
    record(L"Companion lower rail reclaims the entire Finder cell for Start with no bottom search hit",
        dock.dexRow.pill==0&&dock.dexRow.start==0&&dock.HitDex(dock.dexLeft+1)==kDexStartSlot&&
        [&]{const auto source=dock.SearchBounds();return IsRectEmpty(&source)!=FALSE;}());
}

void Dock::CheckDesktopCapture(auto& fixture, auto& record, auto& closeTo, auto& dock, RECT& bounds, float& scale, auto& top) {
    // Let the compositor present owned surfaces; send no input to the desktop.
    ULONGLONG end = GetTickCount64() + 180;
    while (GetTickCount64() < end) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        if (FrameClock::Instance().Active() && !FrameClock::Instance().Early()) FrameClock::Instance().Tick();
        Sleep(6);
    }
    record(L"Dock capture saved", CaptureOwned(dock.apps.Handle(), DataFolder() + L"\\dex-dock.png"));
    record(L"Clock capture saved", CaptureOwned(top.LeftWindow(), DataFolder() + L"\\dex-clock.png"));
    top.CloseMedia();
    int starts=0,apps=0,finders=0;
    dock.startAction=[&]{++starts;};dock.appsAction=[&]{++apps;};dock.searchAction=[&]{++finders;};
    for(int key:{kDexStartSlot,kDexAppsSlot,kSearchSlot}){
        const auto b=dock.DexSlot(key);dock.Click(dock.HitItem(int((b.left+b.right)*scale*.5f)));
    }
    record(L"Three separately painted keys invoke Start, app drawer and Finder exactly once",starts==1&&apps==1&&finders==1);
    fixture.Set("DexDesktop",Json::Of(false));fixture.Set("CompanionTopBar",Json::Of(true));
    bool saved=data::Save(L"settings.json",fixture);style::Reload();dock.Layout();dock.DrawApps();
    record(L"Actual companion lower face captured over the same owned matte",CaptureOwned(dock.apps.Handle(),DataFolder()+L"\\dex-companion-lower.png"));
    GetWindowRect(dock.apps.Handle(),&bounds);
    MONITORINFO where{sizeof(where)};GetMonitorInfoW(dock.Monitor(),&where);
    CheckLowerBounds(record, closeTo, dock, bounds, scale, saved, where);
    dock.ReserveLowerWidgets(128);RECT widget{};record(L"Real lower widget lane remains beside Finder and independent of upper status HWND",
        dock.LowerWidgetLane(widget)&&widget.right-widget.left>=MulDiv(126,GetDpiForWindow(dock.apps.Handle()),96)&&
        widget.top>=bounds.top&&widget.bottom<=bounds.bottom&&widget.right<=bounds.left+int(dock.dexLeft*scale));
    dock.appsLeft=true;dock.Layout();RECT anchor{};
    record(L"Left alignment keeps its real Start anchor and leaves widget room",
        dock.StartLeftRect(anchor)&&anchor.left>=widget.left&&dock.HitDex(dock.dexLeft+dock.dexRow.start+16)==kDexStartSlot);
    dock.forcedCapacity=3;dock.Layout();
    CheckOverflowGeometry(record, dock);
    dock.ToggleOverflow();record(L"Actual More key opens the native overflow flyout",dock.overflow&&dock.overflow->Visible());
    CheckDexPosition(record, dock, bounds, scale);
}

bool Dock::ExerciseDexScale(auto& original, auto& fixture) {
    fixture.Set("DockSizePercent", Json::Of(100.0));
    fixture.Set("DockAutoHide", Json::Of(false));
    bool passed = data::Save(L"settings.json", fixture);
    style::Reload();
    Json checks = Json::Array();
    auto record = [&](const wchar_t* name, bool ok) {
        Json row = Json::Object();
        row.Set("name", Json::Of(std::wstring(name)));
        row.Set("passed", Json::Of(ok));
        checks.Push(std::move(row));
        passed = passed && ok;
    };
    auto closeTo = [](float a, float b) { return std::abs(a - b) < .1f; };
    CheckPlannedRow(record, closeTo);
    float bandHeight = style::Version() == 95 ? 26.f : 36.f;
    float panelTop = style::Version() == 95 ? 34.f : 42.f;
    record(L"Topbar and panel reference geometry", closeTo(TopBar::Height(), bandHeight) && closeTo(TopBar::PanelTop(), panelTop));
    HWND active = GetForegroundWindow();
    RECT workBefore{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workBefore, 0);
    {
        Dock dock(false);
        PopulateDexPins(dock);
        RECT bounds{};
        GetWindowRect(dock.apps.Handle(), &bounds);
        float scale = dock.apps.Scale();
        record(L"Actual full-width dock stays 42 DIP high", closeTo(float(bounds.bottom - bounds.top) / scale, 42));
        CheckDexHits(record, closeTo, dock);
        TopBar top(false);
        top.ProbeMedia();
        RECT band{};
        GetWindowRect(top.LeftWindow(), &band);
        record(L"Actual topbar uses the selected reference band height", closeTo(float(band.bottom - band.top) / scale, bandHeight));
        CheckDesktopCapture(fixture, record, closeTo, dock, bounds, scale, top);
    }
    return CheckWorkAreaRestored(original, passed, checks, record, active, workBefore);
}

bool Dock::CheckDex() {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0))
        return false;
    Json original = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    Json fixture = original;
    fixture.Set("UIVersion",Json::Of(95.));fixture.Set("CompanionTopBar",Json::Of(false));
    fixture.Set("DockAppsLeft",Json::Of(false));fixture.Set("DockAlignLeft",Json::Of(false));
    fixture.Set("DexDesktop", Json::Of(true));
    return ExerciseDexScale(original, fixture);
}
}  // namespace otb
