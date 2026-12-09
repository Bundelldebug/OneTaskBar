#include "dock/TopBar.h"
#include "dock/MediaDrop.h"
#include "desktop/FullscreenMedia.h"
#include "gfx/FrameClock.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "ui/MediaCard.h"
#include "PanelProbe.h"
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
        if(bar.drop)expect(SaveProbeWindow(bar.drop->Handle(),DataFolder()+L"\\companion-top-player.png"),"capture the new top player");
        expect(SaveProbeWindow(bar.glance->Handle(),DataFolder()+L"\\companion-center.png"),"capture the centered pill");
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
