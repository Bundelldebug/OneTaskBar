#include "dock/TopBar.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include <set>
namespace otb {
bool TopBar::CheckSourceSatellites(std::string& log){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    Json original;if(!data::Load(L"settings.json",original))original=Json::Object();
    struct Restore{Json old;~Restore(){data::Save(L"settings.json",old);style::Reload();}}restore{original};
    auto settings=original;settings.Set("CompanionTopBar",Json::Of(true));settings.Set("Animations",Json::Of(false));settings.Set("DexDesktop",Json::Of(false));
    if(!data::Save(L"settings.json",settings))return false;
    style::Reload();
    bool ok=true;
    const auto verify=[&](bool v,const char* s){ok&=v;log+=(v?"PASS ":"FAIL ")+std::string(s)+"\\n";};
    TopBar sample(false);sample.probe=true;sample.Layout();sample.sourceOrder={};
    sample.media=MediaCard::Sample();sample.media.playing=true;
    const activity::Kind types[]={activity::Kind::Timer,activity::Kind::Charging,activity::Kind::Focus,activity::Kind::LMStudio,activity::Kind::Transfer,activity::Kind::ChatGPT};
    sample.activities.clear();
    for(size_t i=0;i<6;++i){activity::Item a;a.kind=types[i];a.key=L"sample"+std::to_wstring(i);a.title=L"Fixture";a.label=a.title;sample.activities.push_back(a);}
    auto refresh=[&]{
        sample.glanceRows=companion::Rows(sample.activities,nullptr);
        if(sample.media.active)sample.glanceRows.insert(sample.glanceRows.begin(),{L"@media",L"Fixture",L"","play"});
        if(sample.glanceRows.empty())sample.glanceRows={{L"@day",L"Home",L"","home"}};
        sample.ArrangeSources();sample.SyncHomeStack(false);sample.DrawGlance();
    };
    refresh();
    verify(sample.glanceKey==L"@media"&&sample.sourceOrder.shown.size()==7,"playing media is main, overflow sources remain available to Home");
    std::vector<RECT> boxes{sample.CompanionSlotBounds()};std::set<HWND> faces;
    bool separate=true,round=true;
    for(const auto& s:sample.satellites)if(s.face&&s.face->Visible()){
        RECT r{},overlap{};GetWindowRect(s.face->Handle(),&r);faces.insert(s.face->Handle());
        for(const auto& prior:boxes)separate&=!IntersectRect(&overlap,&prior,&r);boxes.push_back(r);
        round&=s.face->ElasticContains({(r.left+r.right)/2,(r.top+r.bottom)/2})&&!s.face->ElasticContains({r.left,r.top});
    }
    verify(faces.size()==4&&separate&&round,"four separate nonoverlapping round native inputs; transparent corners pass through");
    const auto tintA=sample.SourceTint(sample.glanceRows[1]),tintB=sample.SourceTint(sample.glanceRows[2]);
    verify(std::abs(tintA.r-tintB.r)+std::abs(tintA.g-tintB.g)+std::abs(tintA.b-tintB.b)>.03f,"clock and charging resolve visibly different source mats");
    auto center=[](const RECT& r){return POINT{(r.left+r.right)/2,(r.top+r.bottom)/2};};
    auto pointer=[&](HWND h,UINT msg,POINT screen,WPARAM buttons){
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(pid!=GetCurrentProcessId())return;
        ScreenToClient(h,&screen);SendMessageW(h,msg,buttons,MAKELPARAM(screen.x,screen.y));
    };
    auto drag=[&](HWND h,RECT from,RECT to){
        pointer(h,WM_LBUTTONDOWN,center(from),MK_LBUTTON);
        pointer(h,WM_MOUSEMOVE,center(to),MK_LBUTTON);
        const bool ghost=sample.sourceDragging&&sample.sourceGhost&&sample.sourceGhost->Visible();
        pointer(h,WM_LBUTTONUP,center(to),0);
        return ghost&&!sample.sourceDragging&&GetCapture()!=h;
    };
    if(faces.size()==4){
        auto& a=sample.satellites[0];auto& b=sample.satellites[1];
        const auto wanted=a.key;
        const bool swapped=drag(a.face->Handle(),a.rect,sample.CompanionSlotBounds());
        verify(swapped&&sample.glanceKey==wanted,"dragging a satellite onto main promotes it without opening or sending a media command");
        refresh();
        verify(sample.glanceKey==wanted,"unchanged playback observation preserves the manual primary");
        const auto first=a.key,second=b.key;
        const bool wings=drag(a.face->Handle(),a.rect,b.rect);
        verify(wings&&a.key==second&&b.key==first&&sample.glanceKey==wanted,"swapping two satellite hit areas leaves the primary untouched");
        const auto dest=b.key;
        const bool mainDropped=drag(sample.glance->Handle(),sample.CompanionSlotBounds(),b.rect);
        verify(mainDropped&&sample.glanceKey==dest,"inverse-mapped main HWND can be dropped back onto a satellite");
        sample.media.title+=L" next";refresh();
        verify(sample.glanceKey==L"@media"&&sample.sourceOrder.manual.empty(),"new playback clears the previous manual priority");
        const auto losing=a.key;
        auto& live=sample.activities;
        pointer(a.face->Handle(),WM_LBUTTONDOWN,center(a.rect),MK_LBUTTON);
        std::erase_if(live,[&](const auto& v){return activity::Key(v)==losing;});
        refresh();
        verify(!sample.sourcePressWindow&&GetCapture()!=a.face->Handle()&&!sample.FindSource(losing),"expiry during a press cancels capture and removes the actual hit target");
    }
    sample.media.playing=false;refresh();
    verify(sample.glanceKey!=L"@media","paused media yields primary to an already-present live activity without requiring a new event");
    activity::Item latest;latest.kind=activity::Kind::Charging;latest.key=L"newest";latest.title=L"Fixture";
    sample.activities.push_back(latest);refresh();
    verify(sample.glanceKey==L"newest","with no playing media the latest observed activity wins");
    sample.ShowReferenceHome(true,true);
    bool allHidden=true;for(const auto& s:sample.satellites)allHidden&=!s.face||!s.face->Visible();
    verify(allHidden&&!sample.homeStack.cards.empty(),"opening Home retires compact windows and exposes the complete expanded stack");
    sample.ShowReferenceHome(false,true);
    sample.media={};sample.activities.clear();refresh();
    verify(sample.glanceKey==L"@day"&&sample.sourceOrder.shown.empty()&&sample.sourceOrder.manual.empty(),"source expiry returns to the uncolored idle Home without storing order");
    return ok;
}
}
