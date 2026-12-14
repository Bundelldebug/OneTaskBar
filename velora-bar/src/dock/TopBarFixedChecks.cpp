#include "dock/TopBar.h"
#include "dock/Dock.h"
#include "dock/CompanionCapture.h"
#include "custom/ClipboardPanel.h"
#include "launcher/QuickPanel.h"
#include "launcher/DetailPanel.h"
#include "launcher/NoticePanel.h"
#include "shell/DataStore.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include <algorithm>
#include <cmath>
namespace otb {
namespace {
void PumpFixed(int ms){
    const auto end=GetTickCount64()+ms;
    do{MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
       if(FrameClock::Instance().Active())FrameClock::Instance().Tick();
       Sleep(7);}while(GetTickCount64()<end);
}
bool SameFixed(const RECT&a,const RECT&b){
    return std::max({abs(a.top-b.top),abs(a.bottom-b.bottom),abs(a.left-b.left),abs(a.right-b.right)})<=1;
}
void ClickFixed(HWND w,const RECT& at){
    POINT p{(at.left+at.right)/2,(at.top+at.bottom)/2};ScreenToClient(w,&p);
    auto lp=MAKELPARAM(p.x,p.y);SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,lp);SendMessageW(w,WM_LBUTTONUP,0,lp);
}
}
void TopBar::CheckWingOverlap(auto& check, auto& bar, auto& key, RECT& full) {
    RECT neighbour{},intersection{};
    const bool visible=bar.right->VisibleFootprint(neighbour);
    check(!visible||!IntersectRect(&intersection,&neighbour,&full)||
              !bar.right->ElasticContains({(intersection.left+intersection.right)/2,(intersection.top+intersection.bottom)/2}),
          "clipboard moves out of the expanding Dock panel's painted and input bounds "+key);
}

void TopBar::CheckFixedSource(auto& check, auto& status, auto& bar, const HWND& host, auto& panels, auto& keys,
    RECT& actual, int& trayPress, auto& sourceOf) {
    for(int i=0;i<3;i++){
        auto& panel=*panels[i];const auto key=std::to_string(keys[i]);
        const RECT source=sourceOf(i);
        const HWND fg=GetForegroundWindow();
        const auto trigger=i==2?source:bar.CompanionControlBounds(i==0);
        ClickFixed(i==2?bar.right->Handle():host,trigger);
        RECT opening{};check(!IsRectEmpty(&source)&&panel.VisibleFootprint(opening)&&SameFixed(source,opening)&&SameFixed(source,actual),
            "start at all physical edges of the entire Dock status capsule or Clipboard "+key);
        check(fg==GetForegroundWindow(),"nonactivating route retains foreground "+key);
        if(i==2)check(bar.FixedSourceSuppressed()&&(!bar.fixedWings[0]||!bar.fixedWings[0]->Visible())&&
                       (!bar.fixedWings[1]||!bar.fixedWings[1]->Visible()),"clipboard does not revive obsolete bell/speaker wings");
        else {
            HRGN input=CreateRectRgn(0,0,0,0);
            const bool noHit=GetWindowRgn(host,input)==NULLREGION;
            DeleteObject(input);
            const POINT middle{(source.left+source.right)/2,(source.top+source.bottom)/2};
            check(status.OwnsStatusFace(&panel)&&noHit&&!status.CompanionStatusHit(middle)&&!bar.FixedSourceSuppressed(),
                  "the real Dock status capsule has no ink or native hit region while its panel owns it "+key);
            ClickFixed(host,status.TrayChevron());
            check(trayPress==0,"a hidden source cannot dispatch an overflow click "+key);
        }
        PumpFixed(540);RECT full{};panel.VisibleFootprint(full);
        const LONG settledSeam=source.top;
        check(std::abs(full.top-settledSeam)<=1&&full.bottom>source.bottom&&full.right-full.left>source.right-source.left&&full.left<=(source.left+source.right)/2&&full.right>(source.left+source.right)/2,
              "settled panel still lines up with the upper source seam "+key);
        if(i!=2){
            CheckWingOverlap(check, bar, key, full);
        }
        RECT crop=full;MapWindowPoints(nullptr,panel.Handle(),reinterpret_cast<POINT*>(&crop),2);
        check(companion_capture::Save(panel.Handle(),crop,DataFolder()+L"\\fixed-upper-"+std::to_wstring(keys[i])+L".png"),
            "capture the real fixture panel "+key);
        SendMessageW(panel.Handle(),WM_KEYDOWN,VK_ESCAPE,0);PumpFixed(450);
        check(!panel.Visible()&&!bar.FixedSourceSuppressed()&&IsWindowVisible(host)&&!status.OwnsStatusFace(&panel),
              "Escape restores the current real status group and original actions "+key);
    }
}

void TopBar::CheckStatusRoute(auto& status, auto& bar, auto& quick, auto& notices, auto& clip, RECT& actual) {
    status.SetQuickAction([&]{
        actual=status.CompanionStatusSource();
        notices.Close();quick.FromDockStatus(status);quick.openWithoutFocus=true;quick.Open();
    });
    status.SetNoticeAction([&]{
        actual=status.CompanionStatusSource();
        quick.Close();notices.FromDockStatus(status);notices.openWithoutFocus=true;notices.Open();
    });
    bar.openCompanionClipboard=[&](const RECT& r){
        actual=r;notices.Close();quick.Close();clip.openWithoutFocus=true;clip.ToggleFromTopCapsule(r,&bar);
    };
}

void TopBar::CheckFlippedWing(auto& check, auto& settings) {
    {

        Dock status(false);
        TopBar bar(false);bar.probe=true;
        const HWND host=status.StatusWindow();
        bar.placeCompanionDockStatus=[&](const RECT& lane){return status.PlaceCompanionStatus(lane);};
        bar.companionDockControl=[&](bool notices){return status.CompanionStatusControl(notices);};
        bar.companionDockStatusHit=[&](POINT point){return status.CompanionStatusHit(point);};
        status.companionStatusFootprintChanged=[&]{bar.RefreshCompanionOffsets();};
        bar.Layout();
        QuickPanel quick;quick.ProbeMedia();
        NoticePanel notices;notices.ProbeSample(false);
        ClipboardPanel clip; // Never starts a clipboard watcher or reads system history.
        LauncherPanel* panels[]{&notices,&quick,&clip};
        const int keys[]{5,7,kCompanionClipboard};
        RECT actual{};
        CheckStatusRoute(status, bar, quick, notices, clip, actual);
        int trayPress=0;
        status.SetTrayAction([&]{++trayPress;});
        const auto sourceOf=[&](int i){return i==2?bar.CompanionButtonBounds(kCompanionClipboard):status.CompanionStatusSource();};
        CheckFixedSource(check, status, bar, host, panels, keys, actual, trayPress, sourceOf);
        ClickFixed(host,status.TrayChevron());
        check(trayPress==1,"the flipped upper tray arrow still invokes its original overflow once after handback");
        settings.Set("Animations",Json::Of(false));data::Save(L"settings.json",settings);style::Reload();
        const RECT last=bar.CompanionButtonBounds(kCompanionClipboard);
        ClickFixed(bar.right->Handle(),last);
        RECT instant{};clip.VisibleFootprint(instant);
        check(clip.Visible()&&instant.top==last.top&&instant.bottom-last.bottom>80&&bar.FixedSourceSuppressed(),"reduced motion is immediately open in place");
        const LONG grip=(instant.left+instant.right)/2,y=instant.top+MulDiv(8,GetDpiForWindow(clip.Handle()),96);
        ClickFixed(clip.Handle(),{grip-1,y-1,grip+1,y+1});
        check(!clip.Visible()&&!bar.FixedSourceSuppressed(),"reduced-motion clipboard handback is immediate");
        status.companionStatusFootprintChanged={};

    }
}

bool TopBar::CheckFixedControls(std::string& report){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    bool ok=true;auto check=[&](bool pass,std::string label){ok&=pass;report+=(pass?"PASS ":"FAIL ")+label+"\n";};
    Json saved;if(!data::Load(L"settings.json",saved))return false;
    Json settings=saved;
    settings.Set("UIVersion",Json::Of(95.));settings.Set("CompanionTopBar",Json::Of(true));settings.Set("Animations",Json::Of(true));
    data::Save(L"settings.json",settings);style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
    CheckFlippedWing(check, settings);
    LauncherPanel::KeepOnDeactivate(false);check(data::Save(L"settings.json",saved),"restored isolated preferences");style::Reload();return ok;
}
} // namespace otb
