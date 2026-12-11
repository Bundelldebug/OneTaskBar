#include "dock/BarWidgets.h"
#include "dock/WidgetPlacement.h"
#include "gfx/FrameClock.h"
#include "shell/DataStore.h"
#include "ui/Style.h"

#include <algorithm>
#include <cmath>

namespace otb {
bool BarWidgets::CheckPlacement(std::string& report) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) return false;
    bool ok = true;
    auto check = [&](bool pass, const char* why) {
        report += std::string(pass ? "PASS " : "FAIL ") + why + "\n";
        ok &= pass;
    };
    using IDs = std::vector<std::wstring>;
    auto migrated = WidgetPlacement::Parse(L"SYSTEM, Focus, world, plugin_v2, WORLD");
    check(migrated.Lane(false)==IDs{L"system",L"focus",L"plugin_v2"} && migrated.Lane(true)==IDs{L"world"},
          "legacy System appears once; the world side and unknown widget order survive");
    auto split = WidgetPlacement::Parse(L"focus,MEMORY,world,System,uptime",L"world,system");
    check(split.Lane(false)==IDs{L"focus",L"uptime"} && split.Lane(true)==IDs{L"world",L"system"},
          "when both existed, System keeps its right slot and other widgets do not move");
    auto ramOnly = WidgetPlacement::Parse(L"focus,MEMORY,world,uptime",L"memory,world");
    check(ramOnly.Lane(false)==IDs{L"focus",L"uptime"} && ramOnly.Lane(true)==IDs{L"system",L"world"},
          "Memory-only keeps the exact right-side slot as System");
    auto staleSide = WidgetPlacement::Parse(L"focus,MEMORY,world,uptime",L"system,world");
    check(staleSide.Lane(false)==IDs{L"focus",L"system",L"uptime"} && staleSide.Lane(true)==IDs{L"world"},
          "a stale System-side setting does not override Memory's actual left slot");
    auto off = WidgetPlacement::Parse(L"focus,world");
    check(!off.Enabled(L"system"), "neither widget selected never adds System");
    migrated.SetEnabled(L"studio",true,true);
    migrated.SetEnabled(L"memory",true,false);
    Json written=Json::Object(); written.Set("BarWidgets",Json::Of(std::wstring(L"stay")));
    migrated.Save(written);
    auto back=WidgetPlacement::Read(written);
    check(back.Lane(true)==IDs{L"world",L"studio"} && !back.Enabled(L"memory") && back.Enabled(L"plugin_v2") &&
          written["BarWidgets"].String()==L"stay","retired Memory cannot be reenabled; serialization leaves dock and other widgets untouched");
    check(!back.Move(L"studio",true,L"focus") && !back.Move(L"studio",true,L"studio") && !back.Move(L"world",true,L"studio"),
          "stale and duplicate-position drops do not change the layout");

    Json original;
    if (!data::Load(L"settings.json",original)) return false;
    Json fixture=original;
    auto model=WidgetPlacement::Parse(L"focus,world,uptime",L"");
    model.Save(fixture);
    fixture.Set("CompanionTopBar",Json::Of(true));
    fixture.Set("Animations",Json::Of(false));
    if (!data::Save(L"settings.json",fixture)) return false;
    style::Reload();
    MONITORINFO display{sizeof(display)};
    GetMonitorInfoW(style::DockMonitor(),&display);
    const LONG center=(display.rcMonitor.left+display.rcMonitor.right)/2;
    const LONG top=display.rcMonitor.top+64;
    RECT l{display.rcMonitor.left+18,top,center-40,top+42},r{center+40,top,display.rcMonitor.right-18,top+42};
    {
        BarWidgets left(true,[&](RECT& v){v=l;return true;},Slot::Left);
        BarWidgets right(true,[&](RECT& v){v=r;return true;},Slot::Right);
        left.PairWith(right);
        left.probe=right.probe=true;
        left.Reload(); right.Reload();
        check(left.strip.Visible() && right.strip.Visible() &&
              left.kinds==std::vector<std::string>{"weather","world"} && right.kinds==std::vector<std::string>{"system"},
              "companion ignores stored sides and shows the curated Weather, World and System");
        constexpr int polls=32;
        const unsigned before=right.stripPlatePaints;
        for(int i=0;i<polls;++i)right.Place(false);
        const auto equalSubmissions=right.stripPlatePaints-before;
        const unsigned baseline=right.stripPlatePaints;
        for(int i=0;i<polls;++i)right.Place();
        const auto forcedSubmissions=right.stripPlatePaints-baseline;
        check(equalSubmissions==0 && forcedSubmissions==polls,
              "unchanged upper poll updates contents but submits no identical glass plates");
        report+="Unchanged System plate submissions (forced vs poll): "+std::to_string(forcedSubmissions)+
                " vs "+std::to_string(equalSubmissions)+" across "+std::to_string(polls)+" calls\n";
        const RECT oldRight=r;
        const unsigned changedBefore=right.stripPlatePaints;
        r.right=r.left+LONG(std::lround(85*right.strip.Scale()));
        right.Place(false);
        r=oldRight;
        right.Place(false);
        check(right.stripPlatePaints==changedBefore+2,
              "real width shrink and recovery still submit new glass without a forced refresh");
        int saves=0;
        left.layoutEdited=right.layoutEdited=[&]{++saves;};
        auto point=[](const BarWidgets& bar,const std::string& kind,double fraction) {
            for (const auto& p:bar.pills) if (p.kind==kind)
                return POINT{bar.placed.left+LONG((p.left+p.width*fraction)*bar.strip.Scale()),(bar.placed.top+bar.placed.bottom)/2};
            return POINT{-32000,-32000};
        };
        auto send=[](BarWidgets& source,UINT m,POINT at,WPARAM w=0) {
            ScreenToClient(source.Handle(),&at);
            SendMessageW(source.Handle(),m,w,MAKELPARAM(at.x,at.y));
        };
        auto current=[](bool rightSide) {
            Json j;data::Load(L"settings.json",j);return WidgetPlacement::Read(j).Lane(rightSide);
        };
        const POINT from=point(left,"world",.5);
        const POINT distant{r.left+40,(r.top+r.bottom)/2};
        send(left,WM_LBUTTONDOWN,from,MK_LBUTTON);
        send(left,WM_MOUSEMOVE,distant,MK_LBUTTON);
        check(!left.dragging && !left.guide && !right.guide && !left.dragGhost,
              "moving a fixed upper widget creates no drag ghost or insertion guides");
        send(left,WM_LBUTTONUP,distant);
        check(current(true).empty() && current(false)==IDs{L"focus",L"world",L"uptime"} &&
              saves==0 && !left.card.Visible(),
              "an attempted cross-wing drag does not open a card or rewrite dormant preferences");
        send(left,WM_LBUTTONDOWN,from,MK_LBUTTON);
        send(left,WM_MOUSEMOVE,distant,MK_LBUTTON);
        send(left,WM_LBUTTONUP,from);
        check(!left.card.Visible() && left.pressedId.empty(),"a sweep returning to its source does not become a click");
        send(left,WM_LBUTTONDOWN,from,MK_LBUTTON);
        send(left,WM_LBUTTONUP,from);
        check(left.card.Visible() && left.studioKind=="world","fixed capsules still open through their native HWND");
        left.Fold();
        const RECT normal=l;
        l.left=l.right-std::max(LONG(40),LONG(std::lround(75*left.strip.Scale())));
        left.FollowCompanionLane({});
        check(left.pills.size()==1 && left.pills[0].kind=="world" && left.overflow==0,
              "narrow curated wing retains World while omitting Weather without a more menu");
        l=normal;
        left.FollowCompanionLane({});
        check(left.pills.size()==2 && left.pills.front().kind=="weather" && left.pills.back().kind=="world" && saves==0,
              "width recovery restores Weather in its fixed order without writing preferences");
        left.Fold();
        left.kinds={"focus","uptime"};
        left.Place();
        if (left.pills.size()==2 && left.pills[1].kind=="uptime") {
            // Normal left lanes are right-aligned: their last capsule has no
            // outward space on the right. Give this synthetic bilateral test
            // enough genuine width on each side, distinct from the constrained
            // World probe below, which checks using every feasible free span.
            const LONG inset=48;
            check(left.compactPlaced.left-left.studioLane.left>=inset,
                  "bilateral fixture has room to move on both sides of the obstacle");
            OffsetRect(&left.compactPlaced,-inset,0);
            left.ApplyStudioReflow();
            const RECT base=left.compactPlaced;
            const RECT first=left.CompactInkArea(left.pills[0]);
            const RECT last=left.CompactInkArea(left.pills[1]);
            auto x=[&](size_t i){ return left.CompactInkArea(left.pills[i]).left; };
            const LONG seam=(first.right+last.left)/2;
            RECT thin{seam,first.top,seam+1,first.bottom};
            InflateRect(&thin, 14, 0);
            left.ReflowFromTopPanel(thin);
            const LONG fromLeft=x(0), fromRight=x(1);
            RECT wide=thin;
            InflateRect(&wide, 14, 0);
            left.ReflowFromTopPanel(wide);
            const RECT movedLeft=left.CompactInkArea(left.pills.front());
            const RECT movedRight=left.CompactInkArea(left.pills.back());
            report+="Bilateral packing: "+std::to_string(first.left)+","+std::to_string(last.left)+" -> "+
                    std::to_string(fromLeft)+","+std::to_string(fromRight)+" -> "+
                    std::to_string(x(0))+","+std::to_string(x(1))+"\n";
            check(fromLeft<first.left && fromRight>last.left && x(0)<fromLeft && x(1)>fromRight &&
                  left.pills.front().visible && left.pills.back().visible &&
                   movedLeft.right<=wide.left && movedRight.left>=wide.right,
                  "external footprint moves actual left and right neighbours farther as it grows");
            left.ReflowFromTopPanel(thin);
            check(x(0)==fromLeft && x(1)==fromRight,
                  "a reversing footprint follows the same geometry without snapping");
            left.ReflowFromTopPanel({});
            check(EqualRect(&base,&left.placed) && x(0)==first.left && x(1)==last.left &&
                  current(false)==IDs{L"focus",L"world",L"uptime"} && saves==0,
                  "clear restores exact visible offsets and writes no widget order");
            if(first.left-left.studioLane.left>=32){
                left.studioRetargetFrom["focus"]=float(first.left-30);
                left.studioRetargetProgress=0;
                left.ApplyStudioReflow();
                const LONG held=x(0);
                left.studioRetargetProgress=.5;
                left.ApplyStudioReflow();
                const RECT mid=left.CompactInkArea(left.pills.front());
                POINT hit{(mid.left+mid.right)/2,(mid.top+mid.bottom)/2};
                ScreenToClient(left.Handle(),&hit);
                HRGN region=CreateRectRgn(0,0,0,0);
                const bool hits=region && GetWindowRgn(left.Handle(),region)!=ERROR && PtInRegion(region,hit.x,hit.y);
                if(region)DeleteObject(region);
                left.studioRetargetFrom.clear();
                left.studioRetargetProgress=1;
                left.ApplyStudioReflow();
                check(held==first.left-30 && mid.left>held && mid.left<first.left &&
                      x(0)==first.left && x(1)==last.left && mid.right<=last.left && hits,
                      "native retargeting holds then eases a real displaced neighbour without moving the other hit region");
            }
        } else check(false, "reflow fixture includes two adjacent widget capsules");
        left.Hide();right.Hide();

        // Recreate the laptop's 500-DIP right lane at 150%, independent of the
        // main user's real panels and fixed placements.
        fixture.Set("Animations",Json::Of(true));
        if(data::Save(L"settings.json",fixture))style::Reload();
        const LONG width=std::min(LONG(750),display.rcMonitor.right-display.rcMonitor.left-20);
        RECT tight{display.rcMonitor.right-width-12,top,
                   display.rcMonitor.right-12,top+51};
        BarWidgets world(true,[&](RECT& lane){lane=tight;return true;},Slot::Right);
        world.probe=true;
        const float zoom=1.5f*96.f/GetDpiForWindow(world.Handle());
        world.strip.SetZoom(zoom);
        world.card.SetZoom(zoom);
        world.kinds={"world","uptime","storage","focus"};
        world.Place();
        check(world.pills.size()==4 && world.pills.front().kind=="world",
              "150 percent World Time fixture starts with three right-wing neighbours");
        if(world.pills.size()==4){
            const auto base=world.compactPlaced;
            const LONG rest=world.CompactInkArea(world.pills[1]).left;
            world.Open(0);
            FrameClock::Instance().Stop(&world);
            const double pace=std::max(.01,style::Pace());
            world.Step(.152/pace);
            world.Step(.25/pace);
            const auto footprint=world.studioFootprint;
            auto neighbours=[&]{
                for(size_t i=1;i<world.pills.size();++i){
                    const auto& pill=world.pills[i];
                    const RECT box=world.CompactInkArea(pill);
                    RECT overlap{};
                    if(!pill.visible || IntersectRect(&overlap,&box,&world.studioFootprint) ||
                       world.HitWidget({(box.left+box.right)/2,(box.top+box.bottom)/2})!=int(i))return false;
                }
                return true;
            };
            check(!IsRectEmpty(&footprint) && world.CompactInkArea(world.pills[1]).left>rest && neighbours(),
                  "150 percent World popover moves every neighbour, preserving all three real hit targets");
            world.Fold();
            FrameClock::Instance().Stop(&world);
            world.Step(.068/pace);
            const auto reversing=world.studioFootprint;
            world.Open(0);
            FrameClock::Instance().Stop(&world);
            check(EqualRect(&reversing,&world.studioFootprint)&&neighbours(),
                  "reversing World close keeps the exact spring footprint and neighbouring hits");
            world.Step(.42/pace);
            world.Fold();
            FrameClock::Instance().Stop(&world);
            world.Step(.35/pace);
            check(!world.card.Visible() && IsRectEmpty(&world.studioFootprint) &&
                  EqualRect(&base,&world.placed) && world.CompactInkArea(world.pills[1]).left==rest,
                  "finished World close restores the exact right-lane capsule positions");
        }
        world.Hide();

        // Fixture: World and Weather on the left, CPU/RAM on the right.
        const auto nt=WidgetPlacement::Parse(L"world,weather,system",L"system");
        nt.Save(fixture);
        if(data::Save(L"settings.json",fixture))style::Reload();
        left.kinds={"weather","world"};
        right.kinds={"system"};
        left.Place();
        right.Place();
        if(left.pills.size()==2 && right.pills.size()==1){
            const double pace=std::max(.01,style::Pace());
            const auto stableWeather=left.RestAnchor(left.pills[0]);
            const auto stableSystem=right.CompactInkArea(right.pills[0]);
            const auto click=[&](BarWidgets& strip,const RECT& box){
                const POINT p{(box.left+box.right)/2,(box.top+box.bottom)/2};
                send(strip,WM_LBUTTONDOWN,p,MK_LBUTTON);
                send(strip,WM_LBUTTONUP,p);
                FrameClock::Instance().Stop(&strip);
            };
            click(left,left.CompactInkArea(left.pills[1]));
            RECT previous=stableWeather;
            bool noCollision=true;
            for(int i=0;i<6;++i){
                left.Step(.02/pace);
                const RECT at=left.CompactInkArea(left.pills[0]);
                RECT overlap{};
                noCollision&=left.pills[0].visible && !IntersectRect(&overlap,&at,&left.studioFootprint);
                previous=at;
            }
            left.Step(.42/pace);
            check(left.studioKind=="world" && left.card.Visible() && noCollision &&
                  left.pills[0].visible && previous.left<stableWeather.left,
                  "curated World opens from its seam and progressively pushes the real Weather capsule outward");

            // Simulate a live displacement retained between two spring frames.
            // The click arrives at the real shifted HWND point, then the callback
            // settles the strip before B prepares its backing and endpoint.
            left.pills[0].left-=10.f/left.strip.Scale();
            left.DrawStudioPlate();
            left.Render();
            const auto shifted=left.CompactInkArea(left.pills[0]);
            const POINT down{(shifted.left+shifted.right)/2,(shifted.top+shifted.bottom)/2};
            send(left,WM_LBUTTONDOWN,down,MK_LBUTTON);
            left.ApplyStudioReflow();
            send(left,WM_LBUTTONUP,down);
            FrameClock::Instance().Stop(&left);
            const auto entered=left.studioFootprint;
            check(left.studioKind=="weather" && EqualRect(&left.studioAnchor,&shifted) &&
                  EqualRect(&left.studioRestAnchor,&stableWeather) &&
                  std::abs(entered.left-shifted.left)<=1 && std::abs(entered.right-shifted.right)<=1,
                  "rapid native switch starts at the clicked visible Weather seam but stores its canonical endpoint");
            left.Step(.42/pace);
            const RECT settled=left.studioFootprint;
            const RECT leftWorld=left.CompactInkArea(left.pills[1]);
            const auto stillSystem=right.CompactInkArea(right.pills[0]);
            check(settled.right<=left.studioLane.right && leftWorld.left>=settled.right &&
                  EqualRect(&stableSystem,&stillSystem),
                  "settled Weather stays in its left wing and does not move or cover right System");

            click(right,stableSystem);
            FrameClock::Instance().Stop(&left);
            right.Step(.15/pace);
            const RECT systemOpening=right.studioFootprint;
            left.Step(.35/pace);
            check(right.studioKind=="system" && right.card.Visible() &&
                  !IsRectEmpty(&systemOpening) && EqualRect(&systemOpening,&left.peerFootprint) &&
                  IsRectEmpty(&right.peerFootprint),
                  "retiring Weather releases only its own reservation while System opens");
            right.Fold();
            FrameClock::Instance().Stop(&right);
            right.Step(.45/pace);
            const auto resetWeather=left.CompactInkArea(left.pills[0]);
            click(left,resetWeather);
            left.Step(.42/pace);
            check(EqualRect(&settled,&left.studioFootprint),
                  "Weather clicked from rest and from a displaced World neighbour settles on the exact same screen pixels");
            left.Fold();
            FrameClock::Instance().Stop(&left);
            left.Step(.45/pace);
            check(EqualRect(&stableWeather,&resetWeather) && current(false)==IDs{L"world",L"weather"} &&
                  current(true)==IDs{L"system"},
                  "rapid switches end at the exact saved positions without altering side or order");
        }else check(false,"NT rapid-switch fixture exposes both left and right widgets");
        left.Hide();
        right.Hide();
    }
    data::Save(L"settings.json",original.IsNull()?Json::Object():original);
    style::Reload();
    return ok;
}
} // namespace otb
