#include "dock/TopBar.h"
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
bool TopBar::CheckFixedControls(std::string& report){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    bool ok=true;auto check=[&](bool pass,std::string label){ok&=pass;report+=(pass?"PASS ":"FAIL ")+label+"\n";};
    Json saved;if(!data::Load(L"settings.json",saved))return false;
    Json settings=saved;
    settings.Set("UIVersion",Json::Of(95.));settings.Set("CompanionTopBar",Json::Of(true));settings.Set("Animations",Json::Of(true));
    data::Save(L"settings.json",settings);style::Reload();
    LauncherPanel::KeepOnDeactivate(true);
    {
        TopBar bar(false);bar.probe=true;bar.Layout();
        QuickPanel quick;quick.ProbeMedia();
        NoticePanel notices;notices.ProbeSample(false);
        ClipboardPanel clip; // The fixture never starts a clipboard watcher or reads system history.
        LauncherPanel* panels[]{&notices,&quick,&clip};
        int keys[]{5,7,kCompanionClipboard};RECT actual{};
        bar.openQuick=[&]{actual=bar.CompanionButtonBounds(7);quick.FromFixedCapsule(bar,7,actual);quick.openWithoutFocus=true;quick.Open();};
        bar.openNotices=[&]{actual=bar.CompanionButtonBounds(5);notices.FromFixedCapsule(bar,5,actual);notices.openWithoutFocus=true;notices.Open();};
        bar.openCompanionClipboard=[&](const RECT& r){actual=r;clip.openWithoutFocus=true;clip.ToggleFromTopCapsule(r,&bar);};
        bar.beforeCompanionOpen=[&](CompanionPanel target){
            const int keep=target==CompanionPanel::Notifications?0:target==CompanionPanel::Quick?1:2;
            for(int j=0;j<3;j++)if(j!=keep&&panels[j]->Visible())panels[j]->Close();
        };
        auto suppressed=[&]{HRGN rg=CreateRectRgn(0,0,0,0);const int kind=GetWindowRgn(bar.right->Handle(),rg);DeleteObject(rg);return bar.FixedSourceSuppressed() && kind==NULLREGION;};
        for(int i=0;i<3;i++){
            auto& panel=*panels[i];auto key=std::to_string(keys[i]);
            const auto source=bar.CompanionButtonBounds(keys[i]);const auto fg=GetForegroundWindow();
            ClickFixed(bar.right->Handle(),source);
            RECT opening{};check(panel.VisibleFootprint(opening)&&SameFixed(source,opening)&&SameFixed(source,actual),"start at all four edges of clicked native slot "+key);
            check(suppressed() && (!bar.fixedWings[i] || !bar.fixedWings[i]->Visible()),"original group has empty native hit region and no duplicate selected icon "+key);
            check(fg==GetForegroundWindow(),"nonactivating hover route does not steal foreground "+key);
            PumpFixed(430);RECT full{};panel.VisibleFootprint(full);
            check(full.top==source.top && full.bottom>source.bottom && full.right-full.left>source.right-source.left,"settled panel occupies original top seam "+key);
            bool peers=true;
            for(int j=0;j<3;j++)if(j!=i){RECT b{},overlap{};peers&=bar.fixedWings[j]&&bar.fixedWings[j]->VisibleFootprint(b)&&!IntersectRect(&overlap,&b,&full);}
            check(peers,"both remaining slots are visible native targets outside opened panel "+key);
            RECT crop=full;MapWindowPoints(nullptr,panel.Handle(),reinterpret_cast<POINT*>(&crop),2);
            check(companion_capture::Save(panel.Handle(),crop,DataFolder()+L"\\fixed-upper-"+std::to_wstring(keys[i])+L".png"),"capture actual upper panel on isolated matte "+key);
            SendMessageW(panel.Handle(),WM_KEYDOWN,VK_ESCAPE,0);PumpFixed(380);
            check(!panel.Visible()&&!bar.FixedSourceSuppressed()&&SameFixed(bar.CompanionButtonBounds(keys[i]),source),"Escape restores original physical slot and the group "+key);
        }
        const RECT source=bar.CompanionButtonBounds(5);ClickFixed(bar.right->Handle(),source);PumpFixed(105);
        const RECT wing=bar.CompanionButtonBounds(7);ClickFixed(bar.fixedWings[1]->Handle(),wing);
        RECT switched{};check(quick.VisibleFootprint(switched)&&SameFixed(switched,wing)&&SameFixed(wing,actual)&&!notices.Visible(),
            "switching directly to a displaced sibling uses its actual pressed position");
        PumpFixed(480);check(suppressed()&&bar.fixedFaces.count(&quick)==1&&bar.fixedFaces.count(&notices)==0,"old exit cannot reveal the group beneath a new owner");
        quick.Close();quick.FromTop(0);quick.openWithoutFocus=true;quick.Open();
        check(quick.Visible()&&!bar.FixedSourceSuppressed()&&bar.fixedFaces.empty(),"lower entry does not inherit a closing upper face");quick.HideNow();
        settings.Set("Animations",Json::Of(false));data::Save(L"settings.json",settings);style::Reload();
        const RECT last=bar.CompanionButtonBounds(9);ClickFixed(bar.right->Handle(),last);RECT instant{};clip.VisibleFootprint(instant);
        check(clip.Visible()&&instant.top==last.top&&instant.bottom-last.bottom>80&&suppressed(),"reduced motion is immediately open in place");
        const LONG grip=(instant.left+instant.right)/2,y=instant.top+MulDiv(8,GetDpiForWindow(clip.Handle()),96);
        ClickFixed(clip.Handle(),{grip-1,y-1,grip+1,y+1});
        check(!clip.Visible()&&!bar.FixedSourceSuppressed()&&SameFixed(last,bar.CompanionButtonBounds(9)),"reduced-motion handback is immediate");
        struct OutputFixture final:DetailPanel{void Load()override{}void Content(ID2D1DeviceContext*)override{}};
        OutputFixture output;
        auto closePeers=bar.beforeCompanionOpen;
        bar.beforeCompanionOpen=[&](CompanionPanel target){if(output.Visible())output.Close();closePeers(target);};
        const RECT speaker=bar.CompanionButtonBounds(7);
        output.FromFixedCapsule(bar,7,speaker,true);output.openWithoutFocus=true;output.OpenPage(L"sound");
        ClickFixed(output.Handle(),speaker);
        RECT q{};check(!output.Visible()&&quick.VisibleFootprint(q)&&q.top==speaker.top,
            "speaker preview keeps click-through to full Quick Settings from the exact speaker seam");quick.HideNow();
    }
    LauncherPanel::KeepOnDeactivate(false);check(data::Save(L"settings.json",saved),"restored isolated preferences");style::Reload();return ok;
}
} // namespace otb
