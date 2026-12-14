#include "dock/TopBar.h"
#include "shell/DataStore.h"
#include "ui/Style.h"
#include "gfx/FrameClock.h"
#include <set>
namespace otb {
void TopBar::CheckSatelliteDrop(auto& verify, auto& sample, auto& refresh, auto& faces) {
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
}

void TopBar::CheckSatelliteFaces(auto& verify, auto& sample, auto& boxes, auto& faces) {
    bool separate = true, round = true;
    for (const auto& satellite : sample.satellites)
        if (satellite.face && satellite.face->Visible()) {
            RECT bounds{}, overlap{};
            GetWindowRect(satellite.face->Handle(), &bounds);
            faces.insert(satellite.face->Handle());
            for (const auto& prior : boxes)
                separate &= !IntersectRect(&overlap, &prior, &bounds);
            boxes.push_back(bounds);
            round &= satellite.face->ElasticContains({(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2}) &&
                     !satellite.face->ElasticContains({bounds.left, bounds.top});
        }
    verify(faces.size()==4&&separate&&round,"four separate nonoverlapping round native inputs; transparent corners pass through");
    const auto tintA=sample.SourceTint(sample.glanceRows[1]),tintB=sample.SourceTint(sample.glanceRows[2]);
    verify(std::abs(tintA.r-tintB.r)+std::abs(tintA.g-tintB.g)+std::abs(tintA.b-tintB.b)>.03f,"clock and charging resolve visibly different source mats");
}

void TopBar::CheckSatelliteMotion(auto& verify, auto& sample, auto& refresh, auto& all, RECT& solo,
    const float& scale, auto& advance) {
    advance(.06);
    RECT halfway{};sample.glance->VisibleFootprint(halfway);
    const auto& orb=sample.satellites[0];
    RECT halfOrb{};bool hasOrb=orb.face&&orb.face->VisibleFootprint(halfOrb);
    verify((halfway.right-halfway.left)<solo.right-solo.left&&hasOrb&&(halfOrb.right-halfOrb.left)>0&&
           (halfOrb.right-halfOrb.left)<int(std::ceil(32*scale)),
           "mid-animation media becomes narrower while the adjoining native circle and its input footprint grow");
    advance(.5);
    RECT one{};sample.glance->VisibleFootprint(one);
    verify(halfway.right-halfway.left>one.right-one.left&&sample.referenceCompactKeys.size()==3,
           "one source spends real space yet keeps usable visible transports");
    sample.activities={all[0],all[1],all[2]};refresh();advance(.5);
    RECT circle{};sample.glance->VisibleFootprint(circle);
    const auto diameter=circle.right-circle.left;
    verify(sample.compactSpace.artwork&&sample.glanceArt&&std::abs(diameter-(circle.bottom-circle.top))<=1&&
           std::abs(diameter-int(std::lround(34.f*scale)))<=2&&sample.referenceCompactKeys.empty()&&sample.CompactMediaKey(17,17)==0,
           "insufficient title room gives a circular actual album cover, with no title or invisible transport targets");
    sample.activities.clear();refresh();
    RECT outer=circle;sample.ExpandForSatellites(outer);
    verify(outer.left<circle.left&&outer.right>circle.right&&sample.compactSpace.Moving()&&sample.referenceCompactKeys.empty(),
           "expiry immediately retires hit zones but the neighbors still reserve their departing extent");
    advance(.07);
    RECT returning{};sample.glance->VisibleFootprint(returning);
    verify(returning.right-returning.left>diameter&&returning.right-returning.left<solo.right-solo.left,
           "space returns to media through an actual intermediate size");
    advance(.5);
    RECT restored{};sample.glance->VisibleFootprint(restored);
    verify(EqualRect(&restored,&solo)&&sample.referenceCompactKeys.size()==3&&!sample.compactSpace.Moving(),
           "session recovers the original shape and buttons and its size animator stops");
}

bool TopBar::CheckPausedMedia(bool& passed, auto& verify, auto& sample, auto& refresh) {
    refresh();
    verify(sample.glanceKey==L"@media"&&sample.sourceOrder.shown.size()==7,"playing media is main, overflow sources remain available to Home");
    std::vector<RECT> boxes{sample.CompanionSlotBounds()};std::set<HWND> faces;
    CheckSatelliteFaces(verify, sample, boxes, faces);
    CheckSatelliteDrop(verify, sample, refresh, faces);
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
    return passed;
}

void TopBar::CheckSourceArrival(auto& settings, auto& verify, auto& sample, auto& refresh) {
    // Isolated narrow/medium design case, independent of physical desktop width.
    const float savedLimit=sample.referenceCompact;
    const auto all=sample.activities;
    sample.referenceCompact=224;
    sample.activities.clear();refresh();
    RECT solo{};sample.glance->VisibleFootprint(solo);
    verify(sample.referenceCompactKeys.size()==3&&!sample.compactSpace.artwork,
           "solo session exposes all three capabilities on the real wide player");
    settings.Set("Animations",Json::Of(true));data::Save(L"settings.json",settings);style::Reload();
    sample.activities={all.front()};refresh();
    RECT start{};sample.glance->VisibleFootprint(start);
    const float scale=sample.glance->Scale();
    const auto advance=[&](double t){
        FrameClock::Instance().Stop(&sample.compactSpace);
        sample.compactSpace.Step(t);
        sample.DrawGlance();
    };
    verify(EqualRect(&solo,&start)&&sample.compactSpace.Moving(),"arrival begins at the previous real media footprint");
    CheckSatelliteMotion(verify, sample, refresh, all, solo, scale, advance);
    settings.Set("Animations",Json::Of(false));data::Save(L"settings.json",settings);style::Reload();
    sample.referenceCompact=savedLimit;sample.activities=all;
}

bool TopBar::CheckSourceSatellites(std::string& log){
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0)||!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0))return false;
    Json original;if(!data::Load(L"settings.json",original))original=Json::Object();
    struct Restore{Json old;~Restore(){data::Save(L"settings.json",old);style::Reload();}}restore{original};
    auto settings=original;settings.Set("CompanionTopBar",Json::Of(true));settings.Set("Animations",Json::Of(false));settings.Set("DexDesktop",Json::Of(false));
    if(!data::Save(L"settings.json",settings))return false;
    style::Reload();
    bool ok=true;
    const auto verify=[&](bool v,const char* s){ok&=v;log+=(v?"PASS ":"FAIL ")+std::string(s)+"\n";};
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
    CheckSourceArrival(settings, verify, sample, refresh);
    return CheckPausedMedia(ok, verify, sample, refresh);
}
}
