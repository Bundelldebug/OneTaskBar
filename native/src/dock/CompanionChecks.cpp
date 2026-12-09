#include "dock/TopBar.h"
#include "dock/MediaDrop.h"
#include "desktop/FullscreenMedia.h"
#include "gfx/FrameClock.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "ui/MediaCard.h"
#include "PanelProbe.h"
#include "dock/CompanionCapture.h"
#include <algorithm>
namespace otb {
namespace {
void Settle(DWORD ms){
    auto end=GetTickCount64()+ms;
    while(GetTickCount64()<end){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        if(FrameClock::Instance().Active())FrameClock::Instance().Tick();Sleep(8);}
}
}
bool TopBar::CheckCompanion(std::string& report){
    bool ok=true;auto expect=[&](bool value,const char* label){report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";ok=value&&ok;};
    {
        using namespace companion_motion;
        companion_motion::Spring spring;spring.Target(true,true,true);spring.Step(.060);expect(spring.value>.26 && spring.Ink()<.02,
            "opening surface leaves seam before its content appears");
        spring.Step(.100);expect(spring.value>1.025 && spring.Ink()>.65,"visible opening overshoot is followed by delayed content");
        spring.Step(.240);expect(spring.value==1 && !spring.moving,"opening stops scheduling frames within 400 ms");
        spring.Target(false,true);spring.Step(.075);expect(spring.Ink()<.1 && spring.value>.15,"closing content recedes ahead of the shape");
        double p=spring.value,v=spring.velocity,ink=spring.Ink();spring.Target(true,true);
        expect(spring.value==p && spring.velocity==v && std::abs(spring.Ink()-ink)<.001,"rapid reopen preserves position, velocity and text opacity");
        spring.Step(.41);spring.Target(false,true);spring.Step(.27);expect(!spring.moving&&spring.value==0,"retract finishes inside 270 ms");
        companion_motion::Spring fast,slow;fast.Target(true,true,true);slow.Target(true,true,true);for(int i=0;i<24;++i)fast.Step(1./120);for(int i=0;i<6;++i)slow.Step(1./30);
        expect(std::abs(fast.value-slow.value)<.000001,"30 and 120 Hz trace the same trajectory");
        spring.Target(true,false);expect(!spring.moving&&spring.value==1&&spring.Ink()==1,"reduced motion shows full ink and geometry immediately");
        Accent a;a.Kick(true);a.Step(.05);float before=a.x;a.Step(.07);expect(before<1 && a.x>1 && a.y<1,"compact face anticipates then widens with reciprocal squash");
        a.Step(.3);expect(a.x==1 && a.y==1,"compact face comes to rest without an idle timer");
        auto early=Panel(.4f,95,102,23,292,176),late=Panel(1.06f,95,102,23,292,176);
        expect(early.y==0 && late.y==0 && late.h>176 && early.h<176,"overshoot expands downward from the same top edge");
    }
    Json original; if(!data::Load(L"settings.json",original)) return false;
    Json fixture=original;fixture.Set("CompanionTopBar",Json::Of(true));fixture.Set("DockEdge",Json::Of(1.));fixture.Set("DexDesktop",Json::Of(true));
    fixture.Set("Animations",Json::Of(false));fixture.Set("UIVersion",Json::Of(95.));data::Save(L"settings.json",fixture);style::Reload();
    expect(style::companionBar && !style::dexStyle && style::dockEdge==3,"companion forces only the effective bottom edge, not the saved edge");
    SYSTEM_POWER_STATUS power{};power.ACLineStatus=0;power.BatteryFlag=2;power.BatteryLifePercent=17;power.SystemStatusFlag=1;
    auto rows=companion::Rows({},&power);expect(rows.size()==2 && rows[0].key==L"power:low"&&rows[1].key==L"power:saver","low battery and energy saver are independent live states");
    power.ACLineStatus=1;expect(companion::Rows({},&power).empty(),"charging removes battery-only advisories");
    power.ACLineStatus=0;power.BatteryFlag=128;expect(companion::Rows({},&power).empty(),"desktop without battery shows no fabricated advisory");
    const auto mark=GetTickCount64();
    expect(!companion::OutputChanged(L"",L"Fixture headset",mark)&&companion::OutputChanged(L"Fixture speaker",L"Fixture headset",mark)
        && companion::HasOutput(mark+9999)&&!companion::HasOutput(mark+10000),"audio-route activity ignores initial state and expires after ten seconds");
    companion::changedOutput.clear();companion::outputUntil=0;
    activity::Item hidden;hidden.kind=activity::Kind::LoginCode;hidden.title=L"654321";
    const auto privateRows=companion::Rows({hidden},nullptr);expect(!privateRows.empty()&&privateRows[0].title.find(L"654321")==std::wstring::npos,"private notice contents are not replicated on the board");
    LauncherPanel::KeepOnDeactivate(true);
    {
        TopBar bar(false);bar.probe=true;bar.media=MediaCard::Sample();bar.activities={};activity::Item timer;timer.kind=activity::Kind::Timer;timer.seconds=42;timer.total=100;bar.activities.push_back(timer);bar.Layout();
        expect(bar.glance->Visible()&&bar.glanceRows.size()>=2,"center surface contains media and an independent activity");
        RECT ctr{},left{},right{},lane{};GetWindowRect(bar.glance->Handle(),&ctr);GetWindowRect(bar.left->Handle(),&left);GetWindowRect(bar.right->Handle(),&right);
        expect(left.right<=ctr.left&&ctr.right<=right.left,"foreground app, centered activity and status do not overlap");
        expect(!bar.CompanionWidgetLane(lane)||(lane.left>=ctr.right&&lane.right<=right.left),"top widgets occupy only the right-hand free lane");
        bar.glanceKey=L"@media";bar.PickGlance(1);expect(bar.glanceKey!=L"@media"&&bar.glanceAmount==1,"cycle and reduced-motion rendering");
        bar.glanceKey=L"@media";bar.OpenGlance();Settle(280);
        expect(bar.drop&&bar.drop->Visible()&&bar.drop->companion,"central media opens the new companion player");
        if(bar.drop){RECT visual{};bool got=bar.drop->VisibleFootprint(visual);
            RECT settled{},seam{};GetWindowRect(bar.glance->Handle(),&settled);bar.glance->VisibleFootprint(seam);
            expect(got && abs(visual.top-seam.top)<=int(5*bar.glance->Scale()),"expanded media and compact face share the live top seam");
            MapWindowPoints(nullptr,bar.drop->Handle(),reinterpret_cast<POINT*>(&visual),2);
            expect(got&&companion_capture::Save(bar.drop->Handle(),visual,DataFolder()+L"\\companion-top-player.png"),"capture the new top player");}
        RECT chip{};bar.glance->VisibleFootprint(chip);MapWindowPoints(nullptr,bar.glance->Handle(),reinterpret_cast<POINT*>(&chip),2);
        expect(companion_capture::Save(bar.glance->Handle(),chip,DataFolder()+L"\\companion-center.png"),"capture the centered pill");
        if(bar.drop)bar.drop->HideNow();
        bar.Conceal(true);expect(!bar.glance->Visible(),"concealment hides the extra surface");
    }
    LauncherPanel::KeepOnDeactivate(false);
    fixture.Set("CompanionTopBar",Json::Of(false));fixture.Set("DexDesktop",Json::Of(false));data::Save(L"settings.json",fixture);style::Reload();
    expect(!style::companionBar&&style::dockEdge==1,"turning the mode off restores the saved dock edge");
    expect(data::Save(L"settings.json",original),"isolated settings restored");style::Reload();return ok;
}
bool FullscreenMedia::CheckActivityHub(std::string& report){
    bool ok=true;auto expect=[&](bool value,const char* label){report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";ok=value&&ok;};
    FullscreenMedia f;f.surface=std::make_unique<Surface>(L"One TaskBar · 활동 보드 검증",false);
    f.surface->Place(100,85,920,520);f.hubEnabled=true;f.Probe(false);f.ProbeViewport(920,520);f.surface->Show();f.Paint();Settle(100);
    expect(f.hubPageSize>=3&&f.hubRows.size()==5,"wide viewport shows a multi-row shelf of real activity types");
    expect(SaveProbeWindow(f.surface->Handle(),DataFolder()+L"\\companion-fullscreen-wide.png"),"capture the wide full-player layout");
    f.HubPress(820);expect(!f.hubSelected.empty(),"a row opens its local read-only detail without invoking a source");
    f.HubPress(820);expect(f.hubSelected.empty(),"second press returns to all activities");f.HubPress(810);expect(f.hubOffset>0,"overflow accesses additional activities");
    f.hubOffset=0;f.ProbeViewport(540,420);f.Paint();Settle(100);
    expect(f.hubPageSize>=1&&f.hubPageSize<=2,"compact viewport switches to a bottom activity strip");
    expect(SaveProbeWindow(f.surface->Handle(),DataFolder()+L"\\companion-fullscreen-compact.png"),"capture compact player and bottom strip");
    f.hubEnabled=false;f.Paint();expect(std::none_of(f.spots.begin(),f.spots.end(),[](const auto& s){return s.id>=810&&s.id<=825;}),"legacy fullscreen removes board controls");
    f.Close();return ok;
}
} // namespace otb
